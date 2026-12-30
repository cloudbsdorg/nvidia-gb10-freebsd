/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem_va.c - VA reservations of the RM memory backend.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <class/cl50a0.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_mem_priv.h"

/* ---- VA ------------------------------------------------------------------ */

void
nvrm_rmm_fill_alloc(NV_MEMORY_ALLOCATION_PARAMS *p, uint64_t bytes)
{
	memset(p, 0, sizeof(*p));
	p->owner = OWNER_ID;
	p->type = NVOS32_TYPE_IMAGE;
	p->size = bytes;
}

/*
 * The VA reservation.
 *
 * The RM places the address, the way NVIDIA's own kernel client does
 * (nv_gpu_ops.c:4998-5060: no fixed address, the RM's own range, and the
 * address it chose comes back in the params, which the client reads as
 * memAllocParams.offset).  We pass the range the VA space's own limits make
 * up, as the RM reported them: the RM clips it to the limits it holds and
 * places the VA inside (vaspaceFillAllocParams_IMPL, vaspace.c:88-104).
 *
 * A fixed address is what the caller asked for, and the RM refuses it when
 * it is outside the space: the low part of a space is reserved (0 is always
 * reserved to represent NULL pointers, nvos.h,
 * NV_VASPACE_ALLOCATION_PARAMETERS, "vaBase"), so a fixed range that leaves
 * the space is not a valid placement.  That is what the board's RM said
 * about our own request of boot 6: "virtmemAllocResources: VA Space alloc
 * failed! Status Code: 0x1f Size: 0x400000 RangeLo: 0x0, RangeHi: 0x3fffff"
 * (the status the client sees is NV_ERR_INSUFFICIENT_RESOURCES, 0x1a).
 *
 * No page size is named: the RM then keeps its own set of page sizes (the
 * mask it reported, 0x211000: 4 KiB, 64 KiB and 2 MiB), and the pages of
 * what is mapped there are the ones the mapping asks for.
 */
int
nvrm_rmm_va_reserve(nvrm_bclient *c, const struct nvrm_va_req *req,
    nvrm_bres **rp, uint64_t *vap, char *err, size_t errlen)
{
	NV_MEMORY_ALLOCATION_PARAMS p;
	nvrm_bres *r;
	NvU32 st;

	r = NVRM_CALLOC(1, sizeof(*r));
	if (r == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	nvrm_rmm_fill_alloc(&p, req->bytes);
	p.flags = NVOS32_ALLOC_FLAGS_VIRTUAL |
	    (req->sparse ? NVOS32_ALLOC_FLAGS_SPARSE : 0);
	if (req->fixed) {
		p.flags |= NVOS32_ALLOC_FLAGS_FIXED_ADDRESS_ALLOCATE;
		p.offset = req->va;
	} else {
		/* The range the VA may take: the space's own limits. */
		p.flags |= NVOS32_ALLOC_FLAGS_USE_BEGIN_END;
		p.rangeLo = c->va_base;
		p.rangeHi = c->va_end - 1;
		/* a reservation that must end below a limit (the field it
		 * goes into is narrower than the space) */
		if (req->limit != 0 && req->limit < c->va_end)
			p.rangeHi = req->limit - 1;
	}
	/* The alignment the caller asked for is a hint: the RM raises it to
	 * its own policy (the largest page size and the compression page
	 * size), and only a hint leaves the RM free to do that. */
	p.alignment = req->align;
	p.flags |= NVOS32_ALLOC_FLAGS_ALIGNMENT_HINT;
	p.hVASpace = c->vaspace;
	r->c = c;
	r->h = nvrm_rm_new_handle(c->s);
	st = nvrm_rm_alloc(c->s, c->device, &r->h, NV50_MEMORY_VIRTUAL, &p,
	    sizeof(p));
	if (st != NV_OK) {
		free(r);
		return (nvrm_rmm_status_fail(err, errlen, "NV50_MEMORY_VIRTUAL "
		    "allocation", st));
	}
	nvrm_rmm_res_link(c, r);
	*rp = r;
	/* The RM's answer: the address it placed the VA at. */
	*vap = p.offset;
	return (NVRM_OK);
}

/* On a refusal the reservation is kept, so the core can retry it. */
int
nvrm_rmm_va_release(nvrm_bres *r, int owner, char *err, size_t errlen)
{
	int rc;

	rc = nvrm_rmm_free_object(r->c, r->h, owner,
	    "freeing the VA reservation", err,
	    errlen);
	if (rc != NVRM_OK)
		return (rc);
	nvrm_rmm_res_unlink(r);
	free(r);
	return (NVRM_OK);
}

/* The same for a VA reservation. */
void
nvrm_rmm_res_forget(nvrm_bres *r)
{
	/* The client may be open still (a release refused at its close) and
	 * others are behind this record in the list: it leaves the list. */
	nvrm_rmm_res_unlink(r);
	free(r);
}
