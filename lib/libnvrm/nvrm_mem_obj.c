/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_obj.c - memory objects of the memory core.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_mem_priv.h"

/* ---- memory objects ------------------------------------------------------ */

static int
page_size_ok(const nvrm_client *cl, uint64_t ps)
{
	unsigned i;

	if (ps == 0)
		return (1);
	if (!NVRM_HAVE(cl->page_sizes))
		return (ps == MIN_PAGE);
	for (i = 0; i < cl->page_sizes.count; i++)
		if (cl->page_sizes.value[i] == ps)
			return (1);
	return (0);
}

static int
check_mem_params(nvrm_client *cl, const nvrm_mem_params *p)
{
	if (!size_ok(p->size, sizeof(*p)))
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_mem_params.size must be 0 or the NVRM_2.0 size "
		    "(offsetof pte_kind), or sizeof(nvrm_mem_params)"));
	if (p->kind != NVRM_MEM_VRAM && p->kind != NVRM_MEM_SYSMEM)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the kind is not VRAM or "
		    "SYSMEM"));
	if (p->flags != 0 || p->reserved != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "flags and reserved must be "
		    "zero in this version"));
	if (p->pte_kind > NVRM_PTE_KIND_MAX_KNOWN)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the page kind %u is not one this version knows (%d to %d)",
		    (unsigned)p->pte_kind, NVRM_PTE_KIND_DEFAULT,
		    NVRM_PTE_KIND_MAX_KNOWN));
	if (p->compress > NVRM_COMPRESS_MAX_KNOWN)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the compression %u is not one this version knows (%d to "
		    "%d)", (unsigned)p->compress, NVRM_COMPRESS_NONE,
		    NVRM_COMPRESS_MAX_KNOWN));
	if (p->bytes == 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "the size is zero"));
	if ((p->alignment & (p->alignment - 1)) != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the alignment is not a power "
		    "of two"));
	if (!page_size_ok(cl, p->page_size))
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the page size is not one this "
		    "GPU supports (nvrm_device_info.page_sizes)"));
	return (NVRM_OK);
}

/* Where an allocation of this kind lands.  A GPU with no video memory of its
 * own (vram_size known to be 0) places VRAM in system memory. */
static int
place_for(const nvrm_client *cl, int kind)
{
	if (kind == NVRM_MEM_SYSMEM)
		return (NVRM_PLACE_SYSMEM);
	if (NVRM_HAVE(cl->vram_size) && cl->vram_size.value == 0)
		return (NVRM_PLACE_SYSMEM);
	return (NVRM_PLACE_VIDMEM);
}

/*
 * The page size of an allocation that did not name one: 64 KiB for video
 * memory of at least that size when the GPU lists 64 KiB, else 4 KiB.  The
 * backend then asks the RM for exactly that, so the size the core checks
 * mappings against is the one the RM uses.
 */
static uint64_t
default_page(const nvrm_client *cl, int place, uint64_t bytes)
{
	if (place == NVRM_PLACE_VIDMEM && bytes >= BIG_PAGE &&
	    page_size_ok(cl, BIG_PAGE))
		return (BIG_PAGE);
	return (MIN_PAGE);
}

static nvrm_mem *
mem_new(nvrm_client *cl, int kind, nvrm_bmem *b, const nvrm_bmem_info *bi)
{
	nvrm_mem *m;

	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL)
		return (NULL);
	m->cl = cl;
	m->b = b;
	m->kind = kind;
	m->place = bi->place;
	m->bytes = bi->bytes;
	m->page_size = bi->page_size;
	m->cpu_attr = nvrm_cpu_attr_rule(bi->place, bi->coherency,
	    cl->host_arm64, &cl->wc_cap);
	m->handle = bi->handle;
	m->pte_kind = bi->pte_kind;
	m->compress = bi->compress;
	m->next = cl->mems;
	cl->mems = m;
	cl->st.allocs++;
	cl->st.live_mem++;
	cl->st.live_bytes += m->bytes;
	return (m);
}

/*
 * Make the core's object for what the backend made, or give it back.  The
 * client lock is held: the object is published in the client's list and
 * counted in its statistics here, and two threads of one client must not
 * lose one another's object.
 */
int
nvrm_mem_adopt(nvrm_client *cl, int kind, nvrm_bmem *b,
    const nvrm_bmem_info *bi, nvrm_mem **memp)
{
	char scratch[sizeof(cl->errmsg)];

	if (nvrm_mem_adopt_hook != NULL)
		nvrm_mem_adopt_hook();
	*memp = mem_new(cl, kind, b, bi);
	if (*memp != NULL)
		return (NVRM_OK);
	nvrm_mem_count_failed(cl, cl->mops->mem_free(b, nvrm_owner_is_me(&cl->owner),
	    scratch, sizeof(scratch)));
	return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
}

int
nvrm_mem_alloc(nvrm_client *cl, const nvrm_mem_params *p, nvrm_mem **memp)
{
	nvrm_balloc a;
	nvrm_bmem_info bi = { .coherency = NVRM_COH_CACHED };
	nvrm_mem_params v13;
	nvrm_bmem *b;
	uint64_t unit;
	int rc;

	/* The structure grew after NVRM_2.0 (pte_kind, compress).  A caller
	 * built against NVRM_2.0 (or 1.3: the same layout) has a structure
	 * that ends at pte_kind, and it may leave size 0, because 0 was "this
	 * structure" to it.  So 0 means that structure, never the grown one:
	 * the members past it are read only from a caller that says it has
	 * them (size == sizeof).  The members the caller does not have are 0
	 * (the default page kind, no compression). */
	if (p->size == 0 || p->size == offsetof(nvrm_mem_params, pte_kind)) {
		memset(&v13, 0, sizeof(v13));
		memcpy(&v13, p, offsetof(nvrm_mem_params, pte_kind));
		v13.size = 0;
		p = &v13;
	}
	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	rc = check_mem_params(cl, p);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	a.kind = (int)p->kind;
	a.place = place_for(cl, a.kind);
	unit = p->page_size != 0 ? p->page_size : default_page(cl, a.place,
	    p->bytes);
	if (p->bytes > UINT64_MAX - (unit - 1)) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
	"the size is too large"));
	}
	a.bytes = (p->bytes + unit - 1) & ~(unit - 1);
	a.alignment = p->alignment;
	a.page_size = unit;
	a.pte_kind = p->pte_kind;
	a.compress = p->compress;
	rc = cl->mops->mem_alloc(cl->bc, &a, &b, &bi, cl->errmsg,
	    sizeof(cl->errmsg));
	if (rc == NVRM_OK)
		rc = nvrm_mem_adopt(cl, a.kind, b, &bi, memp);
	unlock_client(cl);
	return (rc);
}

int
nvrm_mem_register_user(nvrm_client *cl, void *addr, uint64_t bytes,
    nvrm_mem **memp)
{
	nvrm_bmem_info bi = { .coherency = NVRM_COH_CACHED };
	nvrm_bmem *b;
	long page = sysconf(_SC_PAGESIZE);
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	if (bytes == 0 || ((uintptr_t)addr & (page - 1)) != 0 ||
	    (bytes & (page - 1)) != 0) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the pages are not whole host "
		    "pages"));
	}
	rc = cl->mops->mem_register(cl->bc, addr, bytes, &b, &bi, cl->errmsg,
	    sizeof(cl->errmsg));
	if (rc == NVRM_OK)
		rc = nvrm_mem_adopt(cl, NVRM_MEM_USER, b, &bi, memp);
	unlock_client(cl);
	return (rc);
}

/*
 * Unmap one GPU mapping.  If the RM refuses, the mapping is still there: with
 * keep set (an unmap the caller asked for) nothing changes and the call can
 * be retried; without it (the object is being freed) the record stays as an
 * orphan that keeps its addresses out of use and its reservation busy.
 */
int
nvrm_mem_gmap_drop(nvrm_client *cl, nvrm_gmap **pp, int keep)
{
	nvrm_gmap *g = *pp;
	int rc;

	rc = cl->mops->unmap_gpu(g->mem->b, g->res->b, g->va, g->length,
	    nvrm_owner_is_me(&cl->owner), cl->errmsg, sizeof(cl->errmsg));
	nvrm_mem_count_failed(cl, rc);
	if (rc != NVRM_OK && keep)
		return (rc);
	g->mem->ngmaps--;
	cl->st.live_gpu_maps--;
	if (rc != NVRM_OK) {
		g->mem = NULL;
		return (rc);
	}
	g->res->nmaps--;
	*pp = g->next;
	free(g);
	return (NVRM_OK);
}

/* Drop one CPU mapping: tell the backend, close the descriptor and take
 * the record out of the list.  A backend that refuses the unmap does not
 * keep the record: the mapping is gone from the caller's address space
 * either way, and the refusal is counted. */
int
nvrm_mem_cmap_drop(nvrm_mem *m, nvrm_cmap **pp)
{
	nvrm_client *cl = m->cl;
	nvrm_cmap *c = *pp;
	int rc;

	rc = cl->mops->unmap_cpu(m->b, (void *)(uintptr_t)c->addr, c->cookie,
	    nvrm_owner_is_me(&cl->owner), cl->errmsg, sizeof(cl->errmsg));
	nvrm_mem_count_failed(cl, rc);
	close(c->fd);
	*pp = c->next;
	free(c);
	m->ncmaps--;
	cl->st.live_cpu_maps--;
	return (rc);
}

/* Drop every CPU mapping of the object. */
static void
cmap_drop_all(nvrm_mem *m)
{
	while (m->cmaps != NULL)
		(void)nvrm_mem_cmap_drop(m, &m->cmaps);
}

void
nvrm_mem_free(nvrm_mem *m)
{
	nvrm_client *cl = m->cl;
	nvrm_mem **pp;
	nvrm_gmap **gp;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	cmap_drop_all(m);
	for (gp = &cl->gmaps; *gp != NULL;) {
		if ((*gp)->mem == m && nvrm_mem_gmap_drop(cl, gp, 0) == NVRM_OK)
			continue;	/* *gp is the next one now */
		gp = &(*gp)->next;
	}
	nvrm_mem_count_failed(cl, cl->mops->mem_free(m->b,
	    nvrm_owner_is_me(&cl->owner), cl->errmsg, sizeof(cl->errmsg)));
	for (pp = &cl->mems; *pp != m; pp = &(*pp)->next)
		;
	*pp = m->next;
	cl->st.frees++;
	cl->st.live_mem--;
	cl->st.live_bytes -= m->bytes;
	unlock_client(cl);
	free(m);
}

/*
 * The information about an object.  The structure grew after NVRM_2.0 (the
 * handle, the number of CPU mappings, the page kind and the compression
 * policy): a caller built against NVRM_2.0 (or 1.3: the same layout) passes
 * the size up to the handle, or leaves size 0, because 0 was "this
 * structure" to it.  So 0 means that structure and gets only that much
 * back: the library never writes past the structure of a caller that did not
 * say it has the grown one.  A caller that wants every member sets size to
 * sizeof(nvrm_mem_info).
 */
int
nvrm_mem_info_get(const nvrm_mem *m, nvrm_mem_info *info)
{
	const size_t v13 = offsetof(nvrm_mem_info, handle);
	nvrm_client *cl = m->cl;
	nvrm_mem_info full;
	size_t want = info->size == 0 ? v13 : info->size;

	if (want != sizeof(full) && want != v13)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_mem_info.size must be 0 or the NVRM_2.0 size "
		    "(offsetof handle), or sizeof(nvrm_mem_info)"));
	nvrm_client_clear_err(cl);
	lock_client(cl);
	/* The padding is copied out with the members: it must not be stack. */
	memset(&full, 0, sizeof(full));
	full.size = (uint32_t)want;
	full.kind = m->kind;
	full.place = m->place;
	full.cpu_attr = m->cpu_attr;
	full.bytes = m->bytes;
	full.page_size = m->page_size;
	full.cpu_mapped = m->ncmaps != 0;
	full.gpu_maps = m->ngmaps;
	full.handle = m->handle;
	full.cpu_mappings = m->ncmaps;
	full.pte_kind = m->pte_kind;
	full.compress_policy = m->compress;
	unlock_client(cl);
	memcpy(info, &full, want);
	return (NVRM_OK);
}
