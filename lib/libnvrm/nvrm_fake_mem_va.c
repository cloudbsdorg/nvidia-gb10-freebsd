/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_va.c - the fake memory model's VA reservations.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_fake_mem_priv.h"

/* ---- VA ------------------------------------------------------------------ */

/*
 * What the RM asks of a FIXED reservation, from NVIDIA's open sources
 * (virtual_mem.c virtmemAllocResources, vaspace.c vaspaceFillAllocParams,
 * gpu_vaspace.c gvaspaceApplyDefaultAlignment and gvaspaceAlloc, eheap_old.c
 * eheapAlloc): the size is raised to a multiple of the big page size, the
 * address must be a multiple of the larger of the big page size and the
 * compression page size (the granule of the profile), and the whole raised
 * range must lie in free space; a fixed request that fails any of these is
 * answered NV_ERR_INSUFFICIENT_RESOURCES (0x1a), whatever the cause.  The
 * address and the size have their own units: the granule aligns, the big
 * page size (never above the granule) rounds the size.
 */
#define FAKE_RM_INSUFFICIENT_RESOURCES	0x1aU

/* What the reservation takes of the space: the bytes raised to the size unit
 * when the request is fixed.  The core has checked that the address and the
 * bytes lie in the VA space (below 2^57), so nothing here wraps. */
static uint64_t
reserve_span(const nvrm_bclient *c, const struct nvrm_va_req *req)
{
	uint64_t unit, g = nvrm_fake_va_granule_now(c->dev->va_granule);

	if (!req->fixed)
		return (req->bytes);
	unit = c->dev->va_big < g ? c->dev->va_big : g;
	return ((req->bytes + unit - 1) & ~(unit - 1));
}

/* A fixed request the RM refuses; called with the list locked, so that the
 * check and the insertion of the reservation are one step. */
static int
fixed_refused(const nvrm_bclient *c, const struct nvrm_va_req *req,
    uint64_t span)
{
	uint64_t g = nvrm_fake_va_granule_now(c->dev->va_granule);
	const fake_res *o;

	if ((req->va & (g - 1)) != 0)
		return (1);
	for (o = c->res; o != NULL; o = o->next)
		if (req->va < o->va + o->span && o->va < req->va + span)
			return (1);
	return (0);
}

/*
 * The VA reservation.  The fake GPU takes the address the core picked: it
 * has no RM to place it (the RM backend asks the RM, and the RM places the
 * VA inside the space, so the address the core picked is not the address the
 * caller gets).
 */
int
nvrm_fake_va_reserve(nvrm_bclient *c, const struct nvrm_va_req *req,
    nvrm_bres **rp, uint64_t *vap, char *err, size_t errlen)
{
	nvrm_bres *r;

	INJECT(NVRM_FAKE_OP_VA_RESERVE, err, errlen);
	r = NVRM_CALLOC(1, sizeof(*r));
	if (r == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	r->r = NVRM_CALLOC(1, sizeof(*r->r));
	if (r->r == NULL) {
		free(r);
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	r->c = c;
	/* a fixed request keeps its address: the RM honours it */
	r->r->va = nvrm_fake_mem_st.va_place_at != 0 &&
	    (!req->fixed || nvrm_fake_mem_st.va_place_fixed) ?
	    nvrm_fake_mem_st.va_place_at : req->va;
	/* NVRM_FAKE_VA_PLACEMENT=high: top down, 2 MiB aligned, from the end of
	 * the space: the address of an RM that places high in a 57-bit space
	 * (a fixed request keeps its address). */
	if (!req->fixed && nvrm_fake_mem_st.va_place_at == 0 &&
	    getenv("NVRM_FAKE_VA_PLACEMENT") != NULL &&
	    strcmp(getenv("NVRM_FAKE_VA_PLACEMENT"), "high") == 0) {
		/* a reservation with a limit goes top down below it (the RM's
		 * rangeHi), the others top down from the end of the space */
		uint64_t *cursor = req->limit != 0 ? &c->high_limited :
		    &c->high_next;

		if (req->limit != 0 && *cursor == 0)
			*cursor = req->limit;
		if (*cursor >= req->bytes + FAKE_HIGH_ALIGN) {
			*cursor = (*cursor - req->bytes) & ~(FAKE_HIGH_ALIGN - 1);
			r->r->va = *cursor;
		}
	}
	r->r->bytes = req->bytes;
	r->r->span = reserve_span(c, req);
	r->r->sparse = req->sparse;
	nvrm_fake_mem_lock();
	if (req->fixed && fixed_refused(c, req, r->r->span)) {
		nvrm_fake_mem_unlock();
		free(r->r);
		free(r);
		snprintf(err, errlen, "NV50_MEMORY_VIRTUAL allocation failed "
		    "(RM status 0x%x)", FAKE_RM_INSUFFICIENT_RESOURCES);
		return (NVRM_E_RM);
	}
	r->r->next = c->res;
	c->res = r->r;
	nvrm_fake_mem_st.live_res++;
	nvrm_fake_mem_unlock();
	*rp = r;
	*vap = r->r->va;
	nvrm_fake_mem_st.va_place_at = 0;
	nvrm_fake_mem_st.va_place_fixed = 0;
	return (NVRM_OK);
}

int
nvrm_fake_va_release(nvrm_bres *r, int owner, char *err, size_t errlen)
{
	fake_res **pp;

	if (!owner) {
		free(r);
		return (NVRM_OK);
	}
	if (nvrm_fake_chan_busy_release(r->c, "release of address space", err, errlen) != NVRM_OK)
		return (NVRM_E_BUSY);
	INJECT(NVRM_FAKE_OP_VA_RELEASE, err, errlen);
	nvrm_fake_mem_lock();
	for (pp = &r->c->res; *pp != r->r; pp = &(*pp)->next)
		;
	*pp = r->r->next;
	nvrm_fake_mem_st.live_res--;
	nvrm_fake_mem_unlock();
	free(r->r);
	free(r);
	return (NVRM_OK);
}
