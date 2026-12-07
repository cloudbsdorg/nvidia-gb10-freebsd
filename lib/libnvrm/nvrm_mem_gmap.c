/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_gmap.c - GPU mappings of the memory core.
 */

#include <stdint.h>
#include <stdlib.h>

#include "nvrm_mem_priv.h"

/* ---- GPU mappings -------------------------------------------------------- */

static nvrm_reserve *
find_reserve(nvrm_client *cl, uint64_t va, uint64_t len)
{
	nvrm_reserve *r;

	for (r = cl->reserves; r != NULL; r = r->next)
		if (va >= r->va && va - r->va < r->bytes &&
		    len <= r->bytes - (va - r->va))
			return (r);
	return (NULL);
}

static int
overlaps(const nvrm_client *cl, uint64_t va, uint64_t len)
{
	const nvrm_gmap *g;

	for (g = cl->gmaps; g != NULL; g = g->next)
		if (va < g->va + g->length && g->va < va + len)
			return (1);
	return (0);
}

static int
check_map_params(nvrm_mem *m, const nvrm_gpu_map_params *p, uint64_t *len)
{
	nvrm_client *cl = m->cl;
	uint64_t pg = m->page_size;

	if (!size_ok(p->size, sizeof(*p)))
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_gpu_map_params.size must "
		    "be 0 or sizeof(nvrm_gpu_map_params)"));
	if ((p->flags & ~NVRM_MAP_KNOWN_FLAGS) != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
	"unknown mapping flags"));
	if (p->offset >= m->bytes)
		return (nvrm_client_fail(cl, NVRM_E_RANGE,
		    "the offset is outside the "
		    "object"));
	*len = p->length != 0 ? p->length : m->bytes - p->offset;
	if (*len > m->bytes - p->offset)
		return (nvrm_client_fail(cl, NVRM_E_RANGE,
		    "the range runs past the end "
		    "of the object"));
	if ((p->va & (pg - 1)) != 0 || (p->offset & (pg - 1)) != 0 ||
	    (*len & (pg - 1)) != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the address, offset and "
		    "length must be multiples of the object's page size"));
	return (NVRM_OK);
}

int
nvrm_mem_map_gpu(nvrm_mem *m, const nvrm_gpu_map_params *p)
{
	nvrm_client *cl = m->cl;
	nvrm_reserve *r;
	nvrm_gmap *g;
	uint64_t len;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	rc = check_map_params(m, p, &len);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	if (p->va > UINT64_MAX - len ||
	    (r = find_reserve(cl, p->va, len)) == NULL) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_RANGE,
		    "0x%jx+0x%jx is not inside one "
		    "reservation", (uintmax_t)p->va, (uintmax_t)len));
	}
	if (overlaps(cl, p->va, len)) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_RANGE,
		    "0x%jx+0x%jx overlaps another "
		    "mapping", (uintmax_t)p->va, (uintmax_t)len));
	}
	g = NVRM_CALLOC(1, sizeof(*g));
	if (g == NULL) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	}
	rc = cl->mops->map_gpu(m->b, r->b, p->va, p->offset, len,
	    (p->flags & NVRM_MAP_READ_ONLY) != 0, cl->errmsg,
	    sizeof(cl->errmsg));
	if (rc != NVRM_OK) {
		free(g);
		unlock_client(cl);
		return (rc);
	}
	g->va = p->va;
	g->length = len;
	g->res = r;
	g->mem = m;
	g->next = cl->gmaps;
	cl->gmaps = g;
	r->nmaps++;
	m->ngmaps++;
	cl->st.live_gpu_maps++;
	unlock_client(cl);
	return (NVRM_OK);
}

int
nvrm_mem_unmap_gpu(nvrm_mem *m, uint64_t va)
{
	nvrm_client *cl = m->cl;
	nvrm_gmap **pp;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	for (pp = &cl->gmaps; *pp != NULL; pp = &(*pp)->next)
		if ((*pp)->mem == m && (*pp)->va == va) {
			rc = nvrm_mem_gmap_drop(cl, pp, 1);
			unlock_client(cl);
			return (rc);
		}
	unlock_client(cl);
	return (nvrm_client_fail(cl, NVRM_E_INVAL,
	    "the object has no mapping at 0x%jx",
	    (uintmax_t)va));
}

/*
 * Unmap every GPU mapping that overlaps the range.  A mapping that only
 * partly overlaps the range is unmapped in full: the driver maps whole
 * objects, and a part of a mapping cannot be left behind.
 */
int
nvrm_mem_unmap_gpu_range(nvrm_client *cl, uint64_t va, uint64_t length)
{
	nvrm_gmap **pp;
	int rc = NVRM_OK;

	nvrm_client_clear_err(cl);
	if (length == 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
	"the range is empty"));
	if (va > UINT64_MAX - length)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
	"the range wraps around"));
	lock_client(cl);
	for (pp = &cl->gmaps; *pp != NULL;) {
		nvrm_gmap *g = *pp;

		if (g->va >= va + length || va >= g->va + g->length) {
			pp = &g->next;
			continue;
		}
		rc = nvrm_mem_gmap_drop(cl, pp, 1);
		if (rc != NVRM_OK)
			break;	/* the mapping is still there: stop here */
	}
	unlock_client(cl);
	return (rc);
}
