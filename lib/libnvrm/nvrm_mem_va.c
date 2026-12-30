/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_va.c - VA reservations of the memory core.
 */

#include <stdint.h>
#include <stdlib.h>

#include "nvrm_mem_priv.h"

/* ---- VA reservations ----------------------------------------------------- */

static int
check_va_params(nvrm_client *cl, const nvrm_va_params *p, uint64_t *align)
{
	if (p->size != 0 && p->size != sizeof(*p) &&
	    p->size != NVRM_VA_PARAMS_SIZE_2_4)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "nvrm_va_params.size must be 0 or "
		    "sizeof(nvrm_va_params)"));
	if ((p->flags & ~NVRM_VA_KNOWN_FLAGS) != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL, "unknown VA flags"));
	*align = p->alignment != 0 ? p->alignment : MIN_PAGE;
	if ((*align & (*align - 1)) != 0 || *align < MIN_PAGE)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the alignment is not a power "
		    "of two of at least 4 KiB"));
	if (p->bytes == 0 || (p->bytes & (MIN_PAGE - 1)) != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the size is not a multiple of "
		    "4 KiB"));
	if (p->fixed != 0 && (p->fixed & (*align - 1)) != 0)
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "the fixed address is not "
		    "aligned"));
	return (NVRM_OK);
}

/*
 * A reservation that must lie below `limit` (0: anywhere): the caller is
 * going to put the address into a field narrower than the space (the launch
 * method holds a QMD address in 40 bits).  The core places first fit from
 * the bottom; the backend is told the limit (the RM takes it as the top of
 * the range of the allocation, NV_MEMORY_ALLOCATION_PARAMS.rangeHi with
 * NVOS32_ALLOC_FLAGS_USE_BEGIN_END, nvos.h); and an address the backend
 * placed above it is given back and refused, never kept.
 */
int
nvrm_va_reserve_below(nvrm_client *cl, const nvrm_va_params *p,
    uint64_t limit, uint64_t *va)
{
	nvrm_reserve *r;
	uint64_t align, addr, got;
	struct nvrm_va_req req;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	rc = check_va_params(cl, p, &align);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	rc = nvrm_va_alloc(cl->va, p->bytes, align, p->fixed != 0, p->fixed,
	    &addr);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc == NVRM_E_RANGE ? nvrm_client_fail(cl, rc,
		    "the VA space has no "
		    "free range of 0x%jx bytes%s", (uintmax_t)p->bytes,
		    p->fixed != 0 ? " at the fixed address" : "") :
		    nvrm_client_fail(cl, rc, "out of memory"));
	}
	if (limit != 0 && (addr > limit || p->bytes > limit - addr)) {
		nvrm_va_free(cl->va, addr, p->bytes);
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_RANGE, "the VA space has no "
		    "free range of 0x%jx bytes below 0x%jx",
		    (uintmax_t)p->bytes, (uintmax_t)limit));
	}
	r = NVRM_CALLOC(1, sizeof(*r));
	if (r == NULL) {
		nvrm_va_free(cl->va, addr, p->bytes);
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	}
	req.va = addr;
	req.bytes = p->bytes;
	req.align = align;
	req.sparse = (p->flags & NVRM_VA_SPARSE) != 0;
	req.fixed = p->fixed != 0;
	req.limit = limit;
	rc = cl->mops->va_reserve(cl->bc, &req, &r->b, &got,
	    cl->errmsg, sizeof(cl->errmsg));
	if (rc != NVRM_OK) {
		nvrm_va_free(cl->va, addr, p->bytes);
		free(r);
		unlock_client(cl);
		return (rc);
	}
	if (limit != 0 && (got > limit || p->bytes > limit - got)) {
		/* the backend did not keep to the range: not kept */
		(void)cl->mops->va_release(r->b, nvrm_owner_is_me(&cl->owner),
		    cl->errmsg, sizeof(cl->errmsg));
		nvrm_va_free(cl->va, addr, p->bytes);
		free(r);
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_RANGE, "the backend placed "
		    "the reservation at 0x%jx, not below 0x%jx",
		    (uintmax_t)got, (uintmax_t)limit));
	}
	if (got != addr) {
		/*
		 * The backend placed the reservation somewhere else (the RM
		 * chooses the address inside the VA space, the way NVIDIA's
		 * own kernel client does).  The address it chose is the one
		 * the reservation has; ours goes back to the free space.
		 */
		nvrm_va_free(cl->va, addr, p->bytes);
		rc = nvrm_va_take(cl->va, got, p->bytes);
		if (rc != NVRM_OK) {
			/*
			 * The address is not in the VA space the core knows:
			 * the reservation is the backend's, and the core
			 * cannot track it.  Give it back and say so.
			 */
			(void)cl->mops->va_release(r->b, nvrm_owner_is_me(
			    &cl->owner), cl->errmsg, sizeof(cl->errmsg));
			free(r);
			rc = nvrm_client_fail(cl, rc, "the backend placed the "
			    "reservation at 0x%jx, which is not in the VA "
			    "space", (uintmax_t)got);
			unlock_client(cl);
			return (rc);
		}
		addr = got;
	}
	r->va = addr;
	r->bytes = p->bytes;
	r->sparse = (p->flags & NVRM_VA_SPARSE) != 0;
	r->next = cl->reserves;
	cl->reserves = r;
	cl->st.live_reservations++;
	unlock_client(cl);
	*va = addr;
	return (NVRM_OK);
}

int
nvrm_va_reserve(nvrm_client *cl, const nvrm_va_params *p, uint64_t *va)
{
	return (nvrm_va_reserve_below(cl, p, p->size == sizeof(*p) ? p->limit : 0,
	    va));
}

int
nvrm_va_release(nvrm_client *cl, uint64_t va)
{
	nvrm_reserve **pp, *r;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	for (pp = &cl->reserves; *pp != NULL && (*pp)->va != va;
	    pp = &(*pp)->next)
		;
	r = *pp;
	if (r == NULL) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "no reservation starts at 0x%jx",
		    (uintmax_t)va));
	}
	if (r->nmaps != 0) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_BUSY,
		    "the reservation still has "
		    "mappings (or a mapping the RM would not unmap: see "
		    "failed_releases)"));
	}
	/* The backend goes first: if the RM refuses, the reservation stays
	 * (the call can be retried).  A child releases only its own record. */
	rc = cl->mops->va_release(r->b, nvrm_owner_is_me(&cl->owner),
	    cl->errmsg, sizeof(cl->errmsg));
	if (rc != NVRM_OK) {
		nvrm_mem_count_failed(cl, rc);
		unlock_client(cl);
		return (rc);
	}
	*pp = r->next;
	cl->st.live_reservations--;
	/* A child cannot reserve again, so its private allocator need not be
	 * changed (and an allocation failure cannot turn this release into an
	 * error).  Closing the client destroys that allocator. */
	if (!nvrm_owner_is_me(&cl->owner)) {
		free(r);
		unlock_client(cl);
		return (NVRM_OK);
	}
	rc = nvrm_va_free(cl->va, r->va, r->bytes);
	free(r);
	unlock_client(cl);
	if (rc != NVRM_OK)
		return (nvrm_client_fail(cl, rc,
		    "the reservation is released, but its "
		    "addresses are lost to the allocator (%s): they are never "
		    "handed out again", nvrm_strerror(rc)));
	return (NVRM_OK);
}
