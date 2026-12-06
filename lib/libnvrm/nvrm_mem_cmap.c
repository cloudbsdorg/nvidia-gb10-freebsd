/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_cmap.c - CPU mappings and access of the memory core.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_mem_priv.h"

/* ---- CPU mappings and access --------------------------------------------- */

/*
 * The fixed range is taken.  The message says what the caller can do about
 * it: the range overlaps a mapping that is not ours, so the caller chooses
 * another fixed range, or asks for one (fixed = 0).
 */
static int
fixed_busy(nvrm_client *cl, uint64_t fixed)
{
	return (nvrm_client_fail(cl, NVRM_E_BUSY,
	    "the range at 0x%jx overlaps an existing "
	    "mapping: choose a fixed range that overlaps none, or set "
	    "fixed = 0 for an address the library picks", (uintmax_t)fixed));
}

/*
 * Make one CPU mapping of the object.  The fixed address is the address the
 * mapping must have, or 0 for one the backend picks.  An object may have
 * several mappings: each has its own descriptor, because the OS layer
 * carries one mapping per descriptor.
 *
 * A fixed address never replaces another mapping: the backend maps it
 * atomically, so the kernel refuses an occupied range and the answer is
 * NVRM_E_BUSY.  Nothing looks at the range before the map: a check and a
 * map are two steps, and another thread may take the range in between.
 */
static int
map_cpu_locked(nvrm_mem *m, unsigned prot, uint64_t fixed, void **addr)
{
	nvrm_client *cl = m->cl;
	nvrm_cmap *c;
	uint64_t page = (uint64_t)sysconf(_SC_PAGESIZE);
	uint64_t cookie = 0;
	void *a;
	int fd, rc;

	if (m->kind == NVRM_MEM_USER)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "registered user pages are "
		    "already in the caller's address space"));
	if (!cl->allow_map)
		return (nvrm_client_fail(cl, NVRM_E_DENIED,
		    "the client was not opened "
		    "with NVRM_OPEN_ALLOW_MAP"));
	if (prot == 0 || (prot & ~(NVRM_CPU_READ | NVRM_CPU_WRITE)) != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the protection is not "
		    "NVRM_CPU_READ and/or NVRM_CPU_WRITE"));
	if (fixed != 0) {
		if ((fixed % page) != 0)
			return (nvrm_client_fail(cl, NVRM_E_INVAL,
			    "the fixed address is not a "
			    "multiple of the host page size"));
		if (fixed > UINT64_MAX - m->bytes)
			return (nvrm_client_fail(cl, NVRM_E_INVAL,
			    "the fixed address is too high"));
	}
	rc = nvrm_mem_pool_take(cl, nvrm_mem_map_desc_kind(m->place), &fd);
	if (rc != NVRM_OK)
		return (rc);
	rc = cl->mops->map_cpu(m->b, fd, prot, fixed, &a, &cookie, cl->errmsg,
	    sizeof(cl->errmsg));
	if (rc != NVRM_OK) {
		close(fd);
		/* The range was taken: the backend refused it atomically,
		 * and the caller is told which range and what to do about
		 * it. */
		if (rc == NVRM_E_BUSY)
			return (fixed_busy(cl, fixed));
		return (rc);
	}
	c = NVRM_CALLOC(1, sizeof(*c));
	if (c == NULL) {
		(void)cl->mops->unmap_cpu(m->b, a, cookie, 1, cl->errmsg,
		    sizeof(cl->errmsg));
		close(fd);
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	}
	c->addr = (uint64_t)(uintptr_t)a;
	c->length = m->bytes;
	c->fd = fd;
	c->prot = prot;
	c->cookie = cookie;
	/* The mappings are kept in the order they were made: the first one
	 * is the primary mapping the accessors use. */
	if (m->cmaps == NULL) {
		m->cmaps = c;
	} else {
		nvrm_cmap *last = m->cmaps;

		while (last->next != NULL)
			last = last->next;
		last->next = c;
	}
	m->ncmaps++;
	cl->st.live_cpu_maps++;
	*addr = a;
	return (NVRM_OK);
}

int
nvrm_mem_map_cpu(nvrm_mem *m, unsigned prot, void **addr)
{
	nvrm_client *cl = m->cl;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc == NVRM_OK)
		rc = map_cpu_locked(m, prot, 0, addr);
	unlock_client(cl);
	return (rc);
}

int
nvrm_mem_map_cpu_at(nvrm_mem *m, const nvrm_cpu_map_params *p, void **addr)
{
	nvrm_client *cl = m->cl;
	int rc;

	nvrm_client_clear_err(cl);
	if (!size_ok(p->size, sizeof(*p)))
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_cpu_map_params.size must be "
		    "0 or sizeof(nvrm_cpu_map_params)"));
	if ((p->reserved[0] | p->reserved[1] | p->reserved[2] |
	    p->reserved[3]) != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_cpu_map_params.reserved must "
		    "be zero: the options were built for another version of "
		    "libnvrm"));
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc == NVRM_OK)
		rc = map_cpu_locked(m, p->prot, p->fixed, addr);
	unlock_client(cl);
	return (rc);
}

int
nvrm_mem_unmap_cpu(nvrm_mem *m)
{
	nvrm_client *cl = m->cl;
	int rc = NVRM_OK;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	if (m->cmaps == NULL)
		rc = nvrm_client_fail(cl, NVRM_E_INVAL,
	"the object is not mapped");
	else {
		while (m->cmaps != NULL) {
			int r = nvrm_mem_cmap_drop(m, &m->cmaps);

			if (r != NVRM_OK)
				rc = r;
		}
	}
	unlock_client(cl);
	return (rc);
}

int
nvrm_mem_unmap_cpu_at(nvrm_mem *m, uint64_t addr)
{
	nvrm_client *cl = m->cl;
	nvrm_cmap **pp;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	for (pp = &m->cmaps; *pp != NULL; pp = &(*pp)->next)
		if ((*pp)->addr == addr) {
			rc = nvrm_mem_cmap_drop(m, pp);
			unlock_client(cl);
			return (rc);
		}
	unlock_client(cl);
	return (nvrm_client_fail(cl, NVRM_E_INVAL,
	    "the object has no CPU mapping at "
	    "0x%jx", (uintmax_t)addr));
}

/*
 * Replace the CPU mapping at this address with anonymous memory, in place.
 * The range stays mapped, and reads as zeros; the driver is told to forget
 * the mapping it made, without the range being unmapped, so that no other
 * thread can take the address in between.
 *
 * Only the process that opened the client may do this: the driver is told
 * to forget a mapping the parent made, and a child has no right to change
 * the parent's driver state.
 */
int
nvrm_mem_overmap_cpu(nvrm_mem *m, uint64_t addr, uint64_t length)
{
	nvrm_client *cl = m->cl;
	nvrm_cmap **pp;
	int replaced = 0;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	for (pp = &m->cmaps; *pp != NULL; pp = &(*pp)->next)
		if ((*pp)->addr == addr)
			break;
	if (*pp == NULL) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the object has no CPU mapping at "
		    "0x%jx", (uintmax_t)addr));
	}
	if (length == 0)
		length = (*pp)->length;
	if (length != (*pp)->length) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the range is not the range of the "
		    "mapping at 0x%jx", (uintmax_t)addr));
	}
	{
		nvrm_cmap_info ci = {
			.fd = (*pp)->fd,
			.prot = (*pp)->prot,
			.length = (*pp)->length,
			.cookie = (*pp)->cookie
		};

		rc = cl->mops->overmap_cpu(m->b, &ci, (void *)(uintptr_t)addr,
		    &replaced, cl->errmsg, sizeof(cl->errmsg));
	}
	nvrm_mem_count_failed(cl, rc);
	/* The mapping is gone when the backend replaced the range: the range
	 * is the caller's now.  It is gone too when the backend could not
	 * put the original mapping back: the range holds memory that is
	 * not the object's, and a later unmap would take the caller's
	 * memory away.  A refused overmap that left the range alone keeps
	 * the record. */
	if (rc == NVRM_OK || replaced) {
		nvrm_cmap *dead = *pp;

		close(dead->fd);
		*pp = dead->next;
		free(dead);
		m->ncmaps--;
		cl->st.live_cpu_maps--;
	}
	unlock_client(cl);
	return (rc);
}

/* One primitive access of w (1, 2, 4 or 8) bytes at p, to or from buf. */
static void
dev_access(volatile void *p, unsigned w, void *buf, int write)
{
	uint64_t v = 0;

	if (write)
		memcpy(&v, buf, w);
	switch (w) {
	case sizeof(uint64_t):
		if (write)
			*(volatile uint64_t *)p = v;
		else
			v = *(volatile uint64_t *)p;
		break;
	case sizeof(uint32_t):
		if (write)
			*(volatile uint32_t *)p = (uint32_t)v;
		else
			v = *(volatile uint32_t *)p;
		break;
	case sizeof(uint16_t):
		if (write)
			*(volatile uint16_t *)p = (uint16_t)v;
		else
			v = *(volatile uint16_t *)p;
		break;
	default:
		if (write)
			*(volatile uint8_t *)p = (uint8_t)v;
		else
			v = *(volatile uint8_t *)p;
		break;
	}
	if (!write)
		memcpy(buf, &v, w);
}

/* Aligned accesses, the widest that fit: the rule for Device memory. */
static int
dev_copy(nvrm_mem *m, uint8_t *p, uint8_t *buf, size_t len, int write)
{
	nvrm_client *cl = m->cl;
	unsigned w;

	while (len > 0) {
		w = 8;
		while (w > len || ((uintptr_t)p & (w - 1)) != 0)
			w >>= 1;
		if (cl->mops->cpu_access != NULL &&
		    cl->mops->cpu_access(m->cpu_attr, p, w, write) != 0)
			return (nvrm_client_fail(cl, NVRM_E_INVAL,
			    "trapped: an access "
			    "the memory attribute does not allow"));
		dev_access(p, w, buf, write);
		p += w;
		buf += w;
		len -= w;
	}
	return (NVRM_OK);
}

/*
 * The mapping an access goes through: the first one that allows it.  An
 * object may have several mappings with different protections, so the
 * access must go through a mapping that permits it, not through the
 * oldest one.
 */
static nvrm_cmap *
cmap_for(nvrm_mem *m, unsigned prot)
{
	nvrm_cmap *c;

	for (c = m->cmaps; c != NULL; c = c->next)
		if ((c->prot & prot) != 0)
			return (c);
	return (NULL);
}

static int
cpu_rw(nvrm_mem *m, uint64_t off, void *buf, size_t len, int write)
{
	nvrm_client *cl = m->cl;
	nvrm_cmap *c;
	uint8_t *p;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	if (m->cmaps == NULL) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
	"the object is not mapped"));
	}
	c = cmap_for(m, write ? NVRM_CPU_WRITE : NVRM_CPU_READ);
	if (c == NULL) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_DENIED,
		    "no mapping of the object allows "
		    "this access"));
	}
	if (off > m->bytes || len > m->bytes - off) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_RANGE,
		    "the access is outside the "
		    "object"));
	}
	p = (uint8_t *)(uintptr_t)c->addr + off;
	if (m->cpu_attr != NVRM_ATTR_DEVICE) {
		if (write)
			memcpy(p, buf, len);
		else
			memcpy(buf, p, len);
		rc = NVRM_OK;
	} else
		rc = dev_copy(m, p, buf, len, write);
	unlock_client(cl);
	return (rc);
}

int
nvrm_mem_read(nvrm_mem *m, uint64_t off, void *buf, size_t len)
{
	return (cpu_rw(m, off, buf, len, 0));
}

int
nvrm_mem_write(nvrm_mem *m, uint64_t off, const void *buf, size_t len)
{
	return (cpu_rw(m, off, (void *)(uintptr_t)buf, len, 1));
}
