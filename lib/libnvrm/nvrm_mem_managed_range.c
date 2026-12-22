/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_managed_range.c - the managed ranges of a session: a common
 *   address on the CPU and on every GPU, reserved in the VA allocator of every
 *   GPU's client and then mapped from the UVM descriptor at the same offset.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_managed_priv.h"

/* Take a range out of one client's VA allocator, and give it back. */
static int
va_take(nvrm_client *cl, uint64_t addr, uint64_t bytes)
{
	int rc;

	lock_client(cl);
	rc = nvrm_va_take(cl->va, addr, bytes);
	unlock_client(cl);
	return (rc);
}

static void
va_give(nvrm_client *cl, uint64_t addr, uint64_t bytes)
{
	lock_client(cl);
	(void)nvrm_va_free(cl->va, addr, bytes);
	unlock_client(cl);
}

/* The range in the allocator of every GPU but the first (the list's head):
 * all or none. */
static int
take_rest(nvrm_managed *m, uint64_t addr, uint64_t bytes)
{
	nvrm_managed_gpu *g, *u;
	int rc;

	for (g = m->gpus->next; g != NULL; g = g->next) {
		rc = va_take(g->cl, addr, bytes);
		if (rc != NVRM_OK) {
			for (u = m->gpus->next; u != g; u = u->next)
				va_give(u->cl, addr, bytes);
			return (rc);
		}
	}
	return (NVRM_OK);
}

static void
give_rest(nvrm_managed *m, uint64_t addr, uint64_t bytes)
{
	nvrm_managed_gpu *g;

	for (g = m->gpus->next; g != NULL; g = g->next)
		va_give(g->cl, addr, bytes);
}

static void
give_all(nvrm_managed *m, uint64_t addr, uint64_t bytes)
{
	nvrm_managed_gpu *g;

	for (g = m->gpus; g != NULL; g = g->next)
		va_give(g->cl, addr, bytes);
}

/* The mapping, checked: it must have the address the offset names. */
static int
map_checked(nvrm_managed *m, uint64_t addr, uint64_t bytes)
{
	char d[NVRM_MANAGED_MSG];
	uint64_t got = 0;
	int rc;

	d[0] = '\0';
	rc = m->ops->range_map(m->b, addr, bytes, &got, d, sizeof(d));
	if (rc != NVRM_OK)
		return (nvrm_managed_step_fail(m, rc, "map the UVM range", d));
	if (got != addr) {
		d[0] = '\0';
		(void)m->ops->range_unmap(m->b, got, bytes, d, sizeof(d));
		return (nvrm_managed_fail(m, NVRM_E_IO, "the UVM mapping is at "
		    "%#jx, not at the offset %#jx", (uintmax_t)got,
		    (uintmax_t)addr));
	}
	return (NVRM_OK);
}

/* A caller's address: both reservations and the mapping, or nothing. */
static int
place_fixed(nvrm_managed *m, uint64_t addr, uint64_t bytes)
{
	nvrm_managed_gpu *g, *u;
	int rc;

	for (g = m->gpus; g != NULL; g = g->next) {
		rc = va_take(g->cl, addr, bytes);
		if (rc != NVRM_OK) {
			for (u = m->gpus; u != g; u = u->next)
				va_give(u->cl, addr, bytes);
			return (nvrm_managed_fail(m, NVRM_E_BUSY, "the address "
			    "%#jx is outside a GPU's VA space or in use there",
			    (uintmax_t)addr));
		}
	}
	rc = map_checked(m, addr, bytes);
	if (rc != NVRM_OK)
		give_all(m, addr, bytes);
	return (rc);
}

/* An address the library picks: a candidate the CPU address space uses is
 * kept reserved until the search ends, so it is not offered again. */
static int
place_pick(nvrm_managed *m, uint64_t bytes, uint64_t *addrp)
{
	uint64_t rej[NVRM_MANAGED_TRIES], addr = 0;
	nvrm_client *first = m->gpus->cl;
	unsigned n = 0, i;
	int rc = NVRM_E_BUSY;

	while (n < NVRM_MANAGED_TRIES) {
		lock_client(first);
		rc = nvrm_va_alloc(first->va, bytes, NVRM_MANAGED_HUGE_PAGE, 0,
		    0, &addr);
		unlock_client(first);
		if (rc != NVRM_OK) {
			rc = nvrm_managed_fail(m, NVRM_E_RANGE, "no common "
			    "address range of %ju bytes is free",
			    (uintmax_t)bytes);
			break;
		}
		rc = take_rest(m, addr, bytes);
		if (rc == NVRM_OK) {
			rc = map_checked(m, addr, bytes);
			if (rc == NVRM_OK)
				break;
			give_rest(m, addr, bytes);
		} else
			rc = NVRM_E_BUSY;
		rej[n++] = addr;
		if (rc != NVRM_E_BUSY) {
			va_give(first, addr, bytes);
			n--;
			break;
		}
		rc = nvrm_managed_fail(m, NVRM_E_BUSY, "no free address "
		    "in %u tries: pass a fixed address, or free ranges",
		    NVRM_MANAGED_TRIES);
	}
	for (i = 0; i < n; i++)
		va_give(first, rej[i], bytes);
	if (rc == NVRM_OK) {
		/* a candidate that was skipped left its text behind */
		m->errmsg[0] = '\0';
		*addrp = addr;
	}
	return (rc);
}

static void
fill(nvrm_managed_range_info *out, const nvrm_managed_range *r)
{
	out->size = sizeof(*out);
	out->reserved = 0;
	out->addr = r->addr;
	out->requested = r->requested;
	out->length = r->length;
}

int
nvrm_managed_alloc(nvrm_managed *m, const nvrm_managed_alloc_params *p,
    nvrm_managed_range_info *out)
{
	nvrm_managed_range *r;
	uint64_t page = (uint64_t)getpagesize(), bytes, addr = 0;
	int rc;

	if (!nvrm_managed_is_live(m))
		return (NVRM_E_INVAL);
	(void)pthread_mutex_lock(&m->lock);
	m->errmsg[0] = '\0';
	if (p == NULL || out == NULL)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "a range needs its "
		    "parameters and somewhere to be described");
	else if (!nvrm_owner_is_me(&m->owner))
		rc = nvrm_managed_fail(m, NVRM_E_DENIED, "this process did "
		    "not open the session");
	else if (!nvrm_size_ok(p->size, sizeof(*p)) ||
	    !nvrm_size_ok(out->size, sizeof(*out)) || p->flags != 0 ||
	    p->bytes == 0)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "a range needs a "
		    "length, the right sizes and no flags");
	else if (m->gpus == NULL)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "add a GPU to the "
		    "session first");
	else if (p->bytes > UINT64_MAX - (page - 1) ||
	    (p->fixed != 0 && p->fixed > UINT64_MAX -
	    ((p->bytes + page - 1) & ~(page - 1))))
		rc = nvrm_managed_fail(m, NVRM_E_RANGE, "the length or the "
		    "address overflows");
	else if ((p->fixed & (page - 1)) != 0)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "the address is not "
		    "a multiple of the page size");
	else
		rc = NVRM_OK;
	if (rc != NVRM_OK)
		goto out;
	bytes = (p->bytes + page - 1) & ~(page - 1);
	r = NVRM_CALLOC(1, sizeof(*r));
	if (r == NULL) {
		rc = nvrm_managed_fail(m, NVRM_E_NOMEM, "out of memory");
		goto out;
	}
	if (p->fixed != 0) {
		addr = p->fixed;
		rc = place_fixed(m, addr, bytes);
	} else
		rc = place_pick(m, bytes, &addr);
	if (rc != NVRM_OK) {
		free(r);
		goto out;
	}
	r->addr = addr;
	r->requested = p->bytes;
	r->length = bytes;
	r->next = m->ranges;
	m->ranges = r;
	m->nranges++;
	m->requested_bytes += p->bytes;
	m->mapped_bytes += bytes;
	fill(out, r);
out:
	(void)pthread_mutex_unlock(&m->lock);
	return (rc);
}

static nvrm_managed_range **
find(nvrm_managed *m, uint64_t addr)
{
	nvrm_managed_range **pp;

	for (pp = &m->ranges; *pp != NULL; pp = &(*pp)->next)
		if ((*pp)->addr == addr)
			break;
	return (pp);
}

/* Drop a range's record, and keep its reservations. */
static void
range_forget(nvrm_managed *m, nvrm_managed_range **pp)
{
	nvrm_managed_range *r = *pp;

	*pp = r->next;
	m->nranges--;
	m->requested_bytes -= r->requested;
	m->mapped_bytes -= r->length;
	free(r);
}

/* Drop a range's record and its reservations. */
static void
range_drop(nvrm_managed *m, nvrm_managed_range **pp)
{
	give_all(m, (*pp)->addr, (*pp)->length);
	range_forget(m, pp);
}

int
nvrm_managed_free(nvrm_managed *m, uint64_t addr)
{
	nvrm_managed_range **pp;
	char d[NVRM_MANAGED_MSG];
	int rc = NVRM_OK;

	if (!nvrm_managed_is_live(m))
		return (NVRM_E_INVAL);
	(void)pthread_mutex_lock(&m->lock);
	m->errmsg[0] = '\0';
	pp = find(m, addr);
	if (!nvrm_owner_is_me(&m->owner))
		rc = nvrm_managed_fail(m, NVRM_E_DENIED, "this process did "
		    "not open the session");
	else if (*pp == NULL)
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "%#jx is not the "
		    "start of a managed range (nvrm_managed_range_get() gives "
		    "the start)", (uintmax_t)addr);
	else if ((rc = nvrm_managed_drain(m)) == NVRM_OK) {
		/* the GPU must not run on what is unmapped */
		d[0] = '\0';
		rc = m->ops->range_unmap(m->b, addr, (*pp)->length, d,
		    sizeof(d));
		if (rc != NVRM_OK)
			rc = nvrm_managed_step_fail(m, rc, "unmap the UVM "
			    "range", d);
		else
			range_drop(m, pp);
	}
	(void)pthread_mutex_unlock(&m->lock);
	return (rc);
}

int
nvrm_managed_range_get(nvrm_managed *m, uint64_t addr,
    nvrm_managed_range_info *out)
{
	nvrm_managed_range *r;
	int rc = NVRM_E_INVAL;

	if (!nvrm_managed_is_live(m))
		return (NVRM_E_INVAL);
	(void)pthread_mutex_lock(&m->lock);
	m->errmsg[0] = '\0';
	if (out == NULL || !nvrm_size_ok(out->size, sizeof(*out)))
		rc = nvrm_managed_fail(m, rc, "a range query needs somewhere "
		    "of the right size to be described");
	else if (!nvrm_owner_is_me(&m->owner))
		rc = nvrm_managed_fail(m, NVRM_E_DENIED, "this process did "
		    "not open the session");
	else {
		/* Any address inside a range names it. */
		for (r = m->ranges; r != NULL; r = r->next)
			if (addr >= r->addr && addr - r->addr < r->length) {
				fill(out, r);
				rc = NVRM_OK;
				break;
			}
		if (rc != NVRM_OK)
			rc = nvrm_managed_fail(m, rc, "%#jx is in no managed "
			    "range", (uintmax_t)addr);
	}
	(void)pthread_mutex_unlock(&m->lock);
	return (rc);
}

int
nvrm_managed_info_get(nvrm_managed *m, nvrm_managed_info *info)
{
	int rc = NVRM_OK;

	if (!nvrm_managed_is_live(m))
		return (NVRM_E_INVAL);
	(void)pthread_mutex_lock(&m->lock);
	m->errmsg[0] = '\0';
	if (info == NULL || !nvrm_size_ok(info->size, sizeof(*info)))
		rc = nvrm_managed_fail(m, NVRM_E_INVAL, "the answer needs "
		    "somewhere of the right size to be written");
	else if (!nvrm_owner_is_me(&m->owner))
		rc = nvrm_managed_fail(m, NVRM_E_DENIED, "this process did "
		    "not open the session");
	else {
		info->size = sizeof(*info);
		info->gpus = m->ngpus;
		info->channels = m->nchans;
		info->ranges = m->nranges;
		info->requested_bytes = m->requested_bytes;
		info->mapped_bytes = m->mapped_bytes;
	}
	(void)pthread_mutex_unlock(&m->lock);
	return (rc);
}

/* The session closes: every range is unmapped (a child unmaps nothing) and
 * its addresses go back; the first refusal is the answer.  An address whose
 * unmap was refused stays reserved in the allocators: the range may still be
 * mapped, so it is never offered again. */
int
nvrm_managed_ranges_release(nvrm_managed *m)
{
	char d[NVRM_MANAGED_MSG];
	int rc, first = NVRM_OK;

	while (m->ranges != NULL) {
		d[0] = '\0';
		rc = NVRM_OK;
		if (nvrm_owner_is_me(&m->owner))
			rc = m->ops->range_unmap(m->b, m->ranges->addr,
			    m->ranges->length, d, sizeof(d));
		nvrm_managed_keep_first(m, &first, rc == NVRM_OK ? NVRM_OK :
		    nvrm_managed_step_fail(m, rc, "unmap the UVM range", d));
		if (rc != NVRM_OK)
			range_forget(m, &m->ranges);
		else
			range_drop(m, &m->ranges);
	}
	return (first);
}

/* A GPU joins: the ranges that exist must be free in its allocator. */
int
nvrm_managed_ranges_adopt(nvrm_managed *m, nvrm_client *cl)
{
	nvrm_managed_range *r, *u;

	for (r = m->ranges; r != NULL; r = r->next)
		if (va_take(cl, r->addr, r->length) != NVRM_OK) {
			for (u = m->ranges; u != r; u = u->next)
				va_give(cl, u->addr, u->length);
			return (nvrm_managed_fail(m, NVRM_E_BUSY, "a managed "
			    "range at %#jx is in use in the GPU's VA space",
			    (uintmax_t)r->addr));
		}
	return (NVRM_OK);
}

/* A GPU leaves: its allocator gets the ranges' addresses back. */
void
nvrm_managed_ranges_drop_client(nvrm_managed *m, nvrm_client *cl)
{
	nvrm_managed_range *r;

	for (r = m->ranges; r != NULL; r = r->next)
		va_give(cl, r->addr, r->length);
}
