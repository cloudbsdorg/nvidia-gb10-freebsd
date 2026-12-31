/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_obj.c - the fake memory model's objects, mappings and CPU
 *   access.
 */
#include <sys/mman.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_fake_mem_priv.h"

/* ---- objects ------------------------------------------------------------- */

void
nvrm_fake_mem_obj_unref(fake_obj *o)
{
	fake_dev *d = o->dev;
	fake_obj **pp;

	if (--o->refs != 0)
		return;
	nvrm_va_free(d->region[o->place == NVRM_PLACE_VIDMEM ? 0 : 1], o->off,
	    o->bytes);
	nvrm_fake_mem_lock();
	for (pp = &d->objs; *pp != o; pp = &(*pp)->next)
		;
	*pp = o->next;
	nvrm_fake_mem_st.live_objects--;
	nvrm_fake_mem_unlock();
	free(o);
}

static fake_obj *
obj_new(fake_dev *d, int place, uint64_t bytes, uint64_t align,
    uint64_t page_size)
{
	fake_obj *o;
	nvrm_va *region = d->region[place == NVRM_PLACE_VIDMEM ? 0 : 1];
	uint64_t off, host = nvrm_fake_mem_st.host_page;

	if (region == NULL)
		return (NULL);
	if (host == 0)
		host = (uint64_t)sysconf(_SC_PAGESIZE);
	/* A CPU mapping is an mmap at the object's offset: host aligned. */
	if (align < host)
		align = host;
	o = NVRM_CALLOC(1, sizeof(*o));
	if (o == NULL)
		return (NULL);
	if (nvrm_va_alloc(region, bytes, align, 0, 0, &off) != NVRM_OK) {
		free(o);
		return (NULL);
	}
	o->dev = d;
	o->off = off;
	o->bytes = bytes;
	o->page_size = page_size;
	o->place = place;
	o->refs = 1;
	nvrm_fake_mem_lock();
	o->serial = nvrm_fake_mem_st.next_serial++;
	o->next = d->objs;
	d->objs = o;
	nvrm_fake_mem_st.live_objects++;
	nvrm_fake_mem_unlock();
	return (o);
}

/* ---- client -------------------------------------------------------------- */

/*
 * Every wrapper the client made: the client close releases the objects
 * they hold, as the RM frees everything in a client.  A wrapper leaves the
 * list when it is freed; the one the core still holds (the memory of a
 * channel the device refused to stop) leaves it when the core forgets it.
 */
void
nvrm_fake_mem_wrapper_add(nvrm_bclient *c, nvrm_bmem *m)
{
	m->next = c->wrappers;
	c->wrappers = m;
}

static void
wrapper_del(nvrm_bclient *c, nvrm_bmem *m)
{
	nvrm_bmem **pp;

	for (pp = &c->wrappers; *pp != m; pp = &(*pp)->next)
		;
	*pp = m->next;
	m->next = NULL;
}

/* ---- memory -------------------------------------------------------------- */

int
nvrm_fake_mem_alloc(nvrm_bclient *c, const nvrm_balloc *a, nvrm_bmem **mp,
    nvrm_bmem_info *out, char *err, size_t errlen)
{
	nvrm_bmem *m;
	fake_obj *o;
	uint64_t ps = a->page_size;	/* the core always names one */

	INJECT(NVRM_FAKE_OP_ALLOC, err, errlen);
	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	o = obj_new(c->dev, a->place, a->bytes,
	    a->alignment > ps ? a->alignment : ps, ps);
	if (o == NULL) {
		snprintf(err, errlen, "fake backend: out of %s memory",
		    a->place == NVRM_PLACE_VIDMEM ? "video" : "system");
		free(m);
		return (NVRM_E_NOMEM);
	}
	m->c = c;
	m->o = o;
	nvrm_fake_mem_lock();
	m->serial = nvrm_fake_mem_st.next_wrapper++;
	nvrm_fake_mem_unlock();
	m->bytes = o->bytes;
	nvrm_fake_mem_wrapper_add(c, m);
	out->bytes = o->bytes;
	out->page_size = ps;
	out->place = a->place;
	out->handle = o->serial;
	/* The page kind the object has: a request of DEFAULT is the pitch
	 * layout, which is what the fake lays the object out in. */
	out->pte_kind = a->pte_kind == NVRM_PTE_KIND_DEFAULT ?
	    NVRM_PTE_KIND_PITCH : a->pte_kind;
	out->compress = a->compress;
	*mp = m;
	return (NVRM_OK);
}

int
nvrm_fake_mem_register(nvrm_bclient *c, void *addr, uint64_t bytes,
    nvrm_bmem **mp,
    nvrm_bmem_info *out, char *err, size_t errlen)
{
	nvrm_bmem *m;

	INJECT(NVRM_FAKE_OP_REGISTER, err, errlen);
	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	m->c = c;
	m->user = addr;
	nvrm_fake_mem_lock();
	m->serial = nvrm_fake_mem_st.next_wrapper++;
	nvrm_fake_mem_unlock();
	m->bytes = bytes;
	nvrm_fake_mem_wrapper_add(c, m);
	out->bytes = bytes;
	out->page_size = 4096;
	out->place = NVRM_PLACE_SYSMEM;
	out->handle = m->serial;
	/* Registered pages are the caller's own: they have no page kind
	 * and no compression policy of their own. */
	out->pte_kind = NVRM_PTE_KIND_DEFAULT;
	out->compress = NVRM_COMPRESS_NONE;
	*mp = m;
	return (NVRM_OK);
}

/* Whether the GPU mapping g was made by the wrapper m.  Two wrappers can
 * share one object (an import in the same client) or one set of user pages
 * (registered twice), so the object and the pages cannot tell them apart. */
static int
same_wrapper(const fake_map *g, const nvrm_bmem *m)
{
	return (g->wrapper == m->serial);
}

static int
mapped_somewhere(const nvrm_bmem *m)
{
	const fake_map *g;
	int found = 0;

	nvrm_fake_mem_lock();
	for (g = m->c->maps; g != NULL; g = g->next)
		if (same_wrapper(g, m))
			found = 1;
	nvrm_fake_mem_unlock();
	return (found);
}

int
nvrm_fake_mem_free(nvrm_bmem *m, int owner, char *err, size_t errlen)
{
	if (!owner) {
		wrapper_del(m->c, m);
		if (m->o != NULL)
			m->o->orphans++;
		free(m);
		return (NVRM_OK);
	}
	if (nvrm_fake_chan_busy_release(m->c, "free of memory", err, errlen) != NVRM_OK)
		return (NVRM_E_BUSY);
	/* Still mapped (an unmap was refused): like the RM, the mapping keeps
	 * the memory alive, until the client closes. */
	if (mapped_somewhere(m)) {
		m->held_next = m->c->held;
		m->c->held = m;
		return (NVRM_OK);
	}
	if (nvrm_fake_mem_injected(NVRM_FAKE_OP_FREE)) {
		m->held_next = m->c->held;
		m->c->held = m;
		snprintf(err, errlen, "fake backend: operation %d failed "
		    "(injected)", NVRM_FAKE_OP_FREE);
		return (NVRM_E_RM);
	}
	wrapper_del(m->c, m);
	if (m->o != NULL)
		nvrm_fake_mem_obj_unref(m->o);
	free(m);
	return (NVRM_OK);
}

/*
 * The local half of a release: the backend record goes, the device state
 * stays (the device may still be using the memory).  The core calls this
 * after the backend client closed, when the object died with the client.
 */
void
nvrm_fake_mem_forget(nvrm_bmem *m)
{
	free(m);
}

/* The same for a VA reservation: its record goes, the reservation died
 * with the client. */
void
nvrm_fake_res_forget(nvrm_bres *r)
{
	free(r);
}

int
nvrm_fake_map_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t offset,
    uint64_t length, int read_only, char *err, size_t errlen)
{
	fake_map *g;

	INJECT(NVRM_FAKE_OP_MAP_GPU, err, errlen);
	g = NVRM_CALLOC(1, sizeof(*g));
	if (g == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	g->va = va;
	g->length = length;
	g->offset = offset;
	g->wrapper = m->serial;
	g->o = m->o;
	g->user = m->user;
	g->read_only = read_only;
	nvrm_fake_mem_lock();
	g->next = r->c->maps;
	r->c->maps = g;
	nvrm_fake_mem_st.live_maps++;
	nvrm_fake_mem_unlock();
	return (NVRM_OK);
}

int
nvrm_fake_unmap_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t length,
    int owner, char *err, size_t errlen)
{
	fake_map **pp, *g;

	(void)length;
	if (!owner)
		return (NVRM_OK);
	if (nvrm_fake_chan_busy_release(r->c, "unmap of memory", err, errlen) != NVRM_OK)
		return (NVRM_E_BUSY);
	INJECT(NVRM_FAKE_OP_UNMAP_GPU, err, errlen);
	nvrm_fake_mem_lock();
	for (pp = &r->c->maps; !same_wrapper(*pp, m) || (*pp)->va != va;
	    pp = &(*pp)->next)
		;
	g = *pp;
	*pp = g->next;
	nvrm_fake_mem_st.live_maps--;
	nvrm_fake_mem_unlock();
	free(g);
	return (NVRM_OK);
}

int
nvrm_fake_map_cpu(nvrm_bmem *m, int fd, unsigned prot, uint64_t fixed,
    void **addr,
    uint64_t *cookie, char *err, size_t errlen)
{
	void *p;
	int pr = ((prot & NVRM_CPU_READ) ? PROT_READ : 0) |
	    ((prot & NVRM_CPU_WRITE) ? PROT_WRITE : 0);
	int flags = MAP_SHARED;

	INJECT(NVRM_FAKE_OP_MAP_CPU, err, errlen);
	/* MAP_EXCL with MAP_FIXED: the kernel refuses an occupied range
	 * instead of replacing what is there.  A fixed mapping must never
	 * replace another mapping, and the check and the map are one step. */
	if (fixed != 0)
		flags |= MAP_FIXED | MAP_EXCL;
	p = mmap(fixed != 0 ? (void *)(uintptr_t)fixed : NULL, m->o->bytes, pr,
	    flags, fd, (off_t)m->o->off);
	if (p == MAP_FAILED) {
		if (nvrm_mmap_range_taken(fixed, errno)) {
			/* The kernel refuses an occupied range (ENOMEM on
			 * FreeBSD, EEXIST elsewhere) under MAP_FIXED|MAP_EXCL:
			 * the range is taken, and the mapping that is there
			 * stays.  Any other refusal is not about the range. */
			snprintf(err, errlen, "fake backend: the range at "
			    "0x%jx is already mapped or the address space is "
			    "exhausted (errno %d)", (uintmax_t)fixed, errno);
			return (NVRM_E_BUSY);
		}
		snprintf(err, errlen, "fake backend: mmap failed: %s",
		    strerror(errno));
		return (NVRM_E_IO);
	}
	*addr = p;
	*cookie = m->serial;
	return (NVRM_OK);
}

int
nvrm_fake_unmap_cpu(nvrm_bmem *m, void *addr, uint64_t cookie, int owner,
    char *err,
    size_t errlen)
{
	(void)cookie;
	munmap(addr, m->o->bytes);
	if (!owner)
		return (NVRM_OK);
	INJECT(NVRM_FAKE_OP_UNMAP_CPU, err, errlen);
	return (NVRM_OK);
}

/* Replace the mapping with anonymous memory, in place: the range stays
 * mapped and reads as zeros.  The fake has no driver to tell, so the
 * replacement is the whole of it: the range holds anonymous memory when the
 * call succeeds, and still holds the mapping when it does not. */
int
nvrm_fake_overmap_cpu(nvrm_bmem *m, const nvrm_cmap_info *cm, void *addr,
    int *replaced, char *err, size_t errlen)
{
	void *p;

	(void)m;
	*replaced = 0;
	INJECT(NVRM_FAKE_OP_OVERMAP_CPU, err, errlen);
	p = mmap(addr, cm->length, PROT_READ | PROT_WRITE,
	    MAP_FIXED | MAP_ANON, -1, 0);
	if (p == MAP_FAILED) {
		snprintf(err, errlen, "fake backend: the anonymous mapping "
		    "failed: %s", strerror(errno));
		return (NVRM_E_IO);
	}
	*replaced = 1;
	/* The driver refuses to forget the mapping: the range is replaced
	 * and the call fails. */
	INJECT(NVRM_FAKE_OP_OVERMAP_CPU_REFUSED, err, errlen);
	return (NVRM_OK);
}
