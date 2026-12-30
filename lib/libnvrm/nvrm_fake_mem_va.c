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
	r->r->sparse = req->sparse;
	nvrm_fake_mem_lock();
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
