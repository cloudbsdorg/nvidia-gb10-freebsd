/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute_lmem.c - the local memory area of a compute queue.
 *
 * A kernel with a stack, an indirect call, a private array or spills uses
 * local memory: the QMD names the bytes of every thread, and the engine finds
 * the memory in one area it was told of (SET_SHADER_LOCAL_MEMORY and the
 * bytes of it for each TPC, the launch sequence of nvrm_cs.c).  The area is
 * sized for every thread the device can run at once: the warps of an SM, the
 * SMs of a TPC and the TPCs, all of them the device's own (the RM reports
 * them), never a table here.  Two threads that were given the same bytes
 * overlap, which shows at once: the area is the size of the whole device's
 * resident threads or it is wrong.
 *
 * The values and the order of the arithmetic are NVK's
 * (the Vulkan driver of our Mesa fork, nvk_device.c, nvk_slm_area_ensure, MIT).
 */
#include <stdarg.h>
#include <stdint.h>

#include "nvrm_compute_priv.h"

/* NVK's alignments of the pieces of the area, each named by the field or the
 * method that needs it. */
enum {
	LMEM_WARP_THREADS = 32,
	LMEM_WARP_ALIGN = 0x200,	/* NV9097 SET_SHADER_LOCAL_MEMORY_E, per warp */
	LMEM_TPC_ALIGN = 0x8000,	/* NVA0C0 NON_THROTTLED_A SIZE_LOWER */
	LMEM_AREA_ALIGN = 0x20000,	/* NV9097 SET_SHADER_LOCAL_MEMORY_D */
	LMEM_PLACE_TRIES = 4,		/* addresses tried before one is outside the windows */
	LMEM_VRAM_DIVISOR = 2,		/* the area may take half of the video memory */
	LMEM_UNKNOWN_VRAM_MAX_MIB = 1024	/* when the device reports none */
};

static int
mul_ok(uint64_t a, uint64_t b, uint64_t *r)
{
	return (!__builtin_mul_overflow(a, b, r));
}

/* v rounded up to a multiple of the power of two a; 0 when the rounded value
 * does not fit 64 bits (a sum that wrapped would be a small area that the
 * caller takes for a real one). */
static int
align_ok(uint64_t v, uint64_t a, uint64_t *out)
{
	uint64_t sum;

	if (__builtin_add_overflow(v, a - 1, &sum))
		return (0);
	*out = sum & ~(a - 1);
	return (1);
}

/*
 * The call-return stack of a warp is 0 for every class of the rows (every
 * generation the library has a launch layout for): NAK sizes it from the depth of the synchronization stack that only
 * the older generations use (nak/sm70.rs crs_size asserts a depth of 0
 * and answers 0; qmd.rs asserts 0 for QMD 3.0, 4.0 and 5.0), and our PTX
 * compiler cannot make a call that needs one: a .func is inlined where it is
 * called, a call through a register, a function with no body and recursion
 * are refused (ptx/README.md, Slice 4).  The image the compiler answers has
 * no field for a stack size, so none can be asked for here; the formula still
 * takes the number, so that a generation that has one is a change of this
 * constant and of the answer, not of the arithmetic.
 */
int
nvrm_lmem_size_for(uint32_t per_thread, uint32_t crs_bytes,
    uint32_t warps_per_mp, uint32_t mp_per_tpc, uint32_t tpcs,
    nvrm_lmem_size *out)
{
	uint64_t per_mp, per_tpc, total;

	if (per_thread == 0 || warps_per_mp == 0 || mp_per_tpc == 0 || tpcs == 0)
		return (0);
	/* 32 threads of at most 2^32 bytes and a stack of at most 2^32 fit 64 bits
	 * with the rounding: the first alignment cannot overflow. */
	out->per_warp = ((uint64_t)per_thread * LMEM_WARP_THREADS + crs_bytes +
	    LMEM_WARP_ALIGN - 1) & ~(LMEM_WARP_ALIGN - 1);
	if (!mul_ok(out->per_warp, warps_per_mp, &per_mp) ||
	    !mul_ok(per_mp, mp_per_tpc, &per_tpc) ||
	    !align_ok(per_tpc, LMEM_TPC_ALIGN, &out->per_tpc) ||
	    !mul_ok(out->per_tpc, tpcs, &total) ||
	    !align_ok(total, LMEM_AREA_ALIGN, &out->total))
		return (0);
	return (1);
}

/* The device has video memory: it reports a size and the size is not 0 (an
 * SoC reports 0, and a device that does not say reports none). */
static int
have_vram(const nvrm_client *cl)
{
	return (NVRM_HAVE(cl->vram_size) && cl->vram_size.value != 0);
}

/* The most the area may take: half of the device's memory. */
static uint64_t
area_bound(const nvrm_client *cl)
{
	return (have_vram(cl) ? cl->vram_size.value / LMEM_VRAM_DIVISOR :
	    (uint64_t)LMEM_UNKNOWN_VRAM_MAX_MIB << 20);
}

/* A refusal of the queue with the queue's lock held. */
static int
lmem_fail(nvrm_compute *c, int rc, const char *fmt, ...)
{
	char text[160];
	va_list ap;

	va_start(ap, fmt);
	(void)vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	(void)nvrm_client_fail(c->cl, rc, "%s", text);
	return (nvrm_compute_cpass_locked(c, rc));
}

/* Free a memory and an address of an area. */
static void
lmem_release(nvrm_compute *c, nvrm_mem *mem, uint64_t va)
{
	if (mem != NULL)
		nvrm_mem_free(mem);
	if (va != 0)
		(void)nvrm_va_release(c->cl, va);
}

/* Free the area the queue holds (its memory and address only). */
static void
lmem_free(nvrm_compute *c)
{
	lmem_release(c, c->lmem_mem, c->lmem_va);
	c->lmem_mem = NULL;
	c->lmem_va = 0;
}

/* The queue has no area: no number of an old one is left. */
static void
lmem_clear(nvrm_compute *c)
{
	c->lmem_mem = NULL;
	c->lmem_va = 0;
	c->lmem_bytes = 0;
	c->lmem_per_thread = 0;
	c->lmem.va = 0;
	c->lmem.bytes_per_tpc = 0;
}

void
nvrm_compute_lmem_free(nvrm_compute *c)
{
	lmem_free(c);
	lmem_clear(c);
}

/*
 * Address space for the area: below 2^49, never inside the local and shared
 * memory windows.  An address in the windows is kept reserved while the next
 * one is asked for (so the same hole is not handed back) and released after.
 */
static int
lmem_reserve(nvrm_compute *c, uint64_t bytes, uint64_t *out)
{
	nvrm_va_params vp = { .size = sizeof(vp), .bytes = bytes,
	    .alignment = LMEM_AREA_ALIGN, .limit = 1ULL << VA_BITS };
	uint64_t held[LMEM_PLACE_TRIES], va = 0;
	unsigned i, n = 0;
	int rc = NVRM_OK;

	do {
		rc = nvrm_va_reserve(c->cl, &vp, &va);
		if (rc != NVRM_OK || !nvrm_compute_in_windows(c->row, va, bytes))
			break;
		held[n++] = va;
		va = 0;
	} while (n < LMEM_PLACE_TRIES);
	for (i = 0; i < n; i++)
		(void)nvrm_va_release(c->cl, held[i]);
	if (rc == NVRM_OK && va == 0)
		rc = nvrm_client_fail(c->cl, NVRM_E_RANGE, "no address for the "
		    "local memory area outside the local and shared memory "
		    "windows (0x%jx to 0x%jx)", (uintmax_t)window_begin(c->row),
		    (uintmax_t)window_end(c->row));
	*out = va;
	return (rc);
}

/* The new area: its address, video memory, mapped for the GPU only.  A
 * failure frees what it made (the new area only) and leaves nothing set. */
static int
lmem_make(nvrm_compute *c, uint64_t bytes)
{
	nvrm_mem_params mp = { .bytes = bytes };
	nvrm_gpu_map_params gp = { 0 };
	int rc;

	/* video memory when the device has some; an SoC has none and its
	 * system memory is the device's memory */
	mp.kind = have_vram(c->cl) ? NVRM_MEM_VRAM : NVRM_MEM_SYSMEM;
	rc = lmem_reserve(c, bytes, &c->lmem_va);
	if (rc == NVRM_OK)
		rc = nvrm_mem_alloc(c->cl, &mp, &c->lmem_mem);
	gp.va = c->lmem_va;
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_gpu(c->lmem_mem, &gp);
	if (rc != NVRM_OK)
		lmem_free(c);
	return (rc);
}

/*
 * Make the queue's area hold per_thread bytes for each thread (lock held).
 * One area serves every kernel of the queue: it is sized by the most any
 * launch has asked and grows when a kernel asks for more.  Growing waits for
 * the queue to be idle first, so no launch that reads the old area is in
 * flight, and frees the old one after the new one is made.  A device that
 * reports no TPC count, an area above the bound and a failure to make the
 * memory are said in the queue's message.
 */
int
nvrm_compute_lmem_ensure(nvrm_compute *c, uint32_t per_thread,
    uint64_t timeout_ns)
{
	nvrm_lmem_size sz;
	nvrm_mem *old_mem;
	uint64_t bound, old_va;
	char why[160];
	int rc;

	if (per_thread == 0 || (c->lmem_va != 0 &&
	    per_thread <= c->lmem_per_thread))
		return (NVRM_OK);
	if (c->cl->tpc_count == 0 || c->cl->mp_per_tpc == 0 ||
	    c->cl->max_warps_per_mp == 0)
		return (lmem_fail(c, NVRM_E_NOTSUP,
		    "the device does not report its TPCs (%u), the SMs of a "
		    "TPC (%u) and the warps of an SM (%u): the local memory "
		    "area cannot be sized", c->cl->tpc_count,
		    c->cl->mp_per_tpc, c->cl->max_warps_per_mp));
	if (!nvrm_lmem_size_for(per_thread, NVRM_LMEM_CRS_BYTES,
	    c->cl->max_warps_per_mp, c->cl->mp_per_tpc, c->cl->tpc_count, &sz))
		return (lmem_fail(c, NVRM_E_RANGE,
		    "the local memory area for %u bytes of each thread does not "
		    "fit 64 bits", per_thread));
	if ((sz.per_tpc >> NVRM_LMEM_SIZE_BITS) != 0)
		return (lmem_fail(c, NVRM_E_RANGE,
		    "%u bytes of local memory for each thread need %ju bytes "
		    "for each TPC, above the %d-bit size the local memory "
		    "methods take", per_thread, (uintmax_t)sz.per_tpc,
		    NVRM_LMEM_SIZE_BITS));
	bound = area_bound(c->cl);
	if (sz.total > bound)
		return (lmem_fail(c, NVRM_E_NOMEM,
		    "%u bytes of local memory for each thread need an area of "
		    "%ju bytes (%u warps of an SM, %u SMs of a TPC, %u TPCs): "
		    "the most this device gives is %ju", per_thread,
		    (uintmax_t)sz.total, c->cl->max_warps_per_mp,
		    c->cl->mp_per_tpc, c->cl->tpc_count, (uintmax_t)bound));
	/* nothing that reads the old area may be in flight */
	if (c->last_point != 0) {
		rc = nvrm_chan_wait(c->ch, c->last_point, timeout_ns);
		if (rc != NVRM_OK)
			return (lmem_fail(c, rc, "the queue did not go idle "
			    "before its local memory area grew"));
	}
	/* the new area is made beside the old one; when that does not fit
	 * the old one goes first and the make is tried once more */
	old_mem = c->lmem_mem;
	old_va = c->lmem_va;
	c->lmem_mem = NULL;
	c->lmem_va = 0;
	rc = lmem_make(c, sz.total);
	if (rc != NVRM_OK && old_mem != NULL) {
		lmem_release(c, old_mem, old_va);
		old_mem = NULL;
		old_va = 0;
		lmem_clear(c);
		rc = lmem_make(c, sz.total);
	}
	if (rc != NVRM_OK) {
		/* the queue has no area: the next launch makes one */
		lmem_release(c, old_mem, old_va);
		lmem_clear(c);
		snprintf(why, sizeof(why), "%s", nvrm_client_errmsg(c->cl));
		return (lmem_fail(c, rc, "the local memory area of %ju bytes: "
		    "%s", (uintmax_t)sz.total, why));
	}
	lmem_release(c, old_mem, old_va);
	c->lmem_bytes = sz.total;
	c->lmem_per_thread = per_thread;
	c->lmem.va = c->lmem_va;
	c->lmem.bytes_per_tpc = sz.per_tpc;
	return (NVRM_OK);
}
