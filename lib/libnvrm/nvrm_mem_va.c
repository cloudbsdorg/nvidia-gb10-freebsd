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

/* Whether an address is in the low window of the client. */
static int
in_window(const nvrm_client *cl, uint64_t addr)
{
	return (cl->low != NULL && addr >= cl->low_base && addr < cl->low_end);
}

/*
 * What a reservation of the low window takes of the window: whole granules
 * of the RM (nvrm_vainfo.granule).  The RM answers a fixed reservation only when
 * its address is a multiple of its own alignment (the larger of the big page
 * size and the compression page size) and its size, raised to a multiple of
 * the big page size, lies in free space (gvaspaceApplyDefaultAlignment,
 * eheapAlloc), so a block that is not aligned or that shares its last page
 * with the next one is refused with NV_ERR_INSUFFICIENT_RESOURCES (0x1a).
 */
static uint64_t
window_span(const nvrm_client *cl, uint64_t bytes)
{
	return ((bytes + cl->va_granule - 1) & ~(cl->va_granule - 1));
}

/* An address goes back to the allocator it came from, with the bytes it took
 * from it. */
static void
va_give(nvrm_client *cl, uint64_t addr, uint64_t bytes)
{
	if (in_window(cl, addr))
		(void)nvrm_va_free(cl->low, addr, window_span(cl, bytes));
	else
		(void)nvrm_va_free(cl->va, addr, bytes);
}

/* Whether [addr, addr + bytes) ends at or below limit (0: no limit). */
static int
fits_below(uint64_t addr, uint64_t bytes, uint64_t limit)
{
	return (limit == 0 || (addr <= limit && bytes <= limit - addr));
}

/*
 * The core's own choice of address.  A reservation with a limit takes the low
 * window first (the window ends below every limit a field of the classes
 * has); the general allocator serves the others, and these when the window
 * is full.  *window says which one served it.
 */
static int
va_choose(nvrm_client *cl, const nvrm_va_params *p, uint64_t align,
    uint64_t limit, int *window, uint64_t *addr)
{
	*window = 0;
	if (limit != 0 && limit <= NVRM_VA_NARROW_END && p->fixed == 0 &&
	    cl->low != NULL && cl->low_end <= limit &&
	    nvrm_va_alloc(cl->low, window_span(cl, p->bytes), align > cl->va_granule ?
	    align : cl->va_granule, 0, 0, addr) == NVRM_OK) {
		*window = 1;
		return (NVRM_OK);
	}
	return (nvrm_va_alloc(cl->va, p->bytes, align, p->fixed != 0, p->fixed,
	    addr));
}

/*
 * A backend that placed the reservation outside the limit, or off the
 * window address it was told to take: the reservation is given back.  A
 * release the backend refuses is counted (failed_releases); the record is
 * gone with the refusal, as a reservation that cannot be kept is not tracked.
 */
static int
reservation_refused(nvrm_client *cl, nvrm_reserve *r, uint64_t addr,
    uint64_t bytes, const char *why, uint64_t got, uint64_t limit)
{
	int rc;

	rc = cl->mops->va_release(r->b, nvrm_owner_is_me(&cl->owner),
	    cl->errmsg, sizeof(cl->errmsg));
	if (rc != NVRM_OK)
		nvrm_mem_count_failed(cl, rc);
	va_give(cl, addr, bytes);
	free(r);
	return (nvrm_client_fail(cl, NVRM_E_RANGE, "the backend placed the "
	    "reservation at 0x%jx, %s 0x%jx", (uintmax_t)got, why,
	    (uintmax_t)limit));
}

/* The reservation the backend placed elsewhere than the core chose: the
 * address of the backend is the one it has (see below). */
static int
adopt_backend_address(nvrm_client *cl, nvrm_reserve *r, uint64_t addr,
    uint64_t bytes, uint64_t got)
{
	int rc;

	va_give(cl, addr, bytes);
	rc = nvrm_va_take(cl->va, got, bytes);
	if (rc == NVRM_OK)
		return (NVRM_OK);
	/*
	 * The address is not in the VA space the core knows: the reservation
	 * is the backend's, and the core cannot track it.  Give it back and
	 * say so.
	 */
	rc = cl->mops->va_release(r->b, nvrm_owner_is_me(&cl->owner),
	    cl->errmsg, sizeof(cl->errmsg));
	if (rc != NVRM_OK)
		nvrm_mem_count_failed(cl, rc);
	free(r);
	return (nvrm_client_fail(cl, NVRM_E_RANGE, "the backend placed the "
	    "reservation at 0x%jx, which is not in the VA space",
	    (uintmax_t)got));
}

/*
 * The backend's part: it is told the range (the limit; for an address of the
 * window the address itself, as a fixed one) and answers the address it
 * placed the reservation at.  An address above the limit, or off the window
 * address, is refused and given back; an address the core did not choose is
 * the one the reservation has (the RM chooses the address inside the VA
 * space, the way NVIDIA's own kernel client does) and ours goes back to the
 * free space.  On success the record is made and *placed is its address.
 */
static int
backend_place(nvrm_client *cl, const nvrm_va_params *p, uint64_t align,
    uint64_t limit, int window, uint64_t addr, uint64_t *placed)
{
	nvrm_reserve *r;
	struct nvrm_va_req req;
	uint64_t got;
	int rc;

	r = NVRM_CALLOC(1, sizeof(*r));
	if (r == NULL) {
		va_give(cl, addr, p->bytes);
		return (nvrm_client_fail(cl, NVRM_E_NOMEM, "out of memory"));
	}
	req.va = addr;
	req.bytes = p->bytes;
	req.align = align;
	req.sparse = (p->flags & NVRM_VA_SPARSE) != 0;
	req.fixed = p->fixed != 0 || window;
	req.limit = limit;
	rc = cl->mops->va_reserve(cl->bc, &req, &r->b, &got,
	    cl->errmsg, sizeof(cl->errmsg));
	if (rc != NVRM_OK) {
		va_give(cl, addr, p->bytes);
		free(r);
		return (rc);
	}
	if (!fits_below(got, p->bytes, limit))
		return (reservation_refused(cl, r, addr, p->bytes,
		    "not below", got, limit));
	if (window && got != addr)
		return (reservation_refused(cl, r, addr, p->bytes,
		    "not at the window address", got, addr));
	if (got != addr) {
		rc = adopt_backend_address(cl, r, addr, p->bytes, got);
		if (rc != NVRM_OK)
			return (rc);
	}
	r->va = got;
	r->bytes = p->bytes;
	r->sparse = (p->flags & NVRM_VA_SPARSE) != 0;
	r->next = cl->reserves;
	cl->reserves = r;
	cl->st.live_reservations++;
	*placed = got;
	return (NVRM_OK);
}

/* The refusal of a reservation the core could not place. */
static int
no_range(nvrm_client *cl, const nvrm_va_params *p, uint64_t limit, int rc)
{
	if (rc != NVRM_E_RANGE)
		return (nvrm_client_fail(cl, rc, "out of memory"));
	if (limit != 0)
		return (nvrm_client_fail(cl, rc, "the VA space has no free "
		    "range of 0x%jx bytes below 0x%jx%s", (uintmax_t)p->bytes,
		    (uintmax_t)limit, limit <= NVRM_VA_NARROW_END ?
		    " (the low window of the client is full)" : ""));
	return (nvrm_client_fail(cl, rc, "the VA space has no free range of "
	    "0x%jx bytes%s", (uintmax_t)p->bytes,
	    p->fixed != 0 ? " at the fixed address" : ""));
}

/*
 * A reservation that must lie below `limit` (0: anywhere): the caller is
 * going to put the address into a field narrower than the space (the launch
 * method holds a QMD address in 40 bits).  A limit of 2^40 or less is served
 * from the low window of the client while that has room (a limit above it,
 * a program address of 49 bits, is not: it would use the window up), the
 * general allocator serves the others; the backend is told the limit (the RM
 * takes it as the top of the range of the allocation,
 * NV_MEMORY_ALLOCATION_PARAMS.rangeHi with NVOS32_ALLOC_FLAGS_USE_BEGIN_END,
 * nvos.h) and, for an address of the window, the address itself.
 */
int
nvrm_va_reserve_below(nvrm_client *cl, const nvrm_va_params *p,
    uint64_t limit, uint64_t *va)
{
	uint64_t align, addr;
	int rc, window;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc == NVRM_OK)
		rc = check_va_params(cl, p, &align);
	if (rc == NVRM_OK) {
		rc = va_choose(cl, p, align, limit, &window, &addr);
		if (rc != NVRM_OK)
			rc = no_range(cl, p, limit, rc);
	}
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	/* what is not served by the window may not reach into it: the window
	 * is the library's own, whatever the backend would place there */
	if (!window && limit != 0 && cl->low != NULL && limit > cl->low_base &&
	    limit <= cl->low_end)
		limit = cl->low_base;
	if (!fits_below(addr, p->bytes, limit)) {
		va_give(cl, addr, p->bytes);
		rc = nvrm_client_fail(cl, NVRM_E_RANGE, "the VA space has no "
		    "free range of 0x%jx bytes below 0x%jx",
		    (uintmax_t)p->bytes, (uintmax_t)limit);
	} else
		rc = backend_place(cl, p, align, limit, window, addr, va);
	unlock_client(cl);
	return (rc);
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
	rc = nvrm_va_free(in_window(cl, r->va) ? cl->low : cl->va, r->va,
	    in_window(cl, r->va) ? window_span(cl, r->bytes) : r->bytes);
	free(r);
	unlock_client(cl);
	if (rc != NVRM_OK)
		return (nvrm_client_fail(cl, rc,
		    "the reservation is released, but its "
		    "addresses are lost to the allocator (%s): they are never "
		    "handed out again", nvrm_strerror(rc)));
	return (NVRM_OK);
}
