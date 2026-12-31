/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_chan_compute.c - the compute launch of the fake channel engine:
 *   the QMD check and the one program it runs.
 */

#include <stdint.h>
#include <string.h>

#include "nvrm_fake_chan_priv.h"

#include "chips/shared/qmd_layout.h"
#include "nvrm_cs.h"

/* The fake runs a single program that needs CB0 and one parameter. */
static int
qmd_ok(const nvrm_cs_class *row, const uint32_t *q, uint64_t prog)
{
	const nvrm_qmd_layout *l = row->layout;
	unsigned i;

	if (nvrm_qmd_get(q, l->major) != row->qmd_major ||
	    nvrm_qmd_get(q, l->minor) != row->qmd_minor)
		return (0);
	if (l->type.name != NULL &&
	    nvrm_qmd_get(q, l->type) != NVRM_QMD_TYPE_GRID_CTA)
		return (0);
	for (i = 0; i < nitems(l->grid); i++)
		if (!nvrm_qmd_get(q, l->grid[i]) || !nvrm_qmd_get(q, l->threads[i]))
			return (0);
	if (!nvrm_qmd_get(q, l->registers) || prog == 0 ||
	    prog % NVRM_COMPUTE_CODE_ALIGN != 0)
		return (0);
	return (nvrm_qmd_get(q, l->cb_valid) != 0 &&
	    nvrm_qmd_get(q, l->cb_size) >=
	    (NVRM_CB0_PARAMS + 12 + NVRM_QMD_CBUF_UNIT_BYTES - 1) /
	    NVRM_QMD_CBUF_UNIT_BYTES);
}

/* NVRM_FAKE_FOREIGN_KERNELS=count lets a program that is not the fake's own
 * be counted as launched, not computed, so that a program can be led further
 * than its first kernel.  It is said once on stderr: a run with it is never
 * a result of computing. */
static int foreign_mode;	/* NVRM_FAKE_FOREIGN_KERNELS, read once at open */

void
nvrm_fake_foreign_read(void)
{
	const char *v = getenv("NVRM_FAKE_FOREIGN_KERNELS");

	pthread_mutex_lock(&nvrm_fake_chan_lock);
	foreign_mode = v != NULL && strcmp(v, "count") == 0;
	pthread_mutex_unlock(&nvrm_fake_chan_lock);
}

int
nvrm_fake_foreign_kernels(void)
{
	static int said;

	if (!foreign_mode)
		return (0);
	if (!said) {
		said = 1;
		fprintf(stderr, "nvrm fake: NVRM_FAKE_FOREIGN_KERNELS=count: "
		    "kernels that are not the fake's own are counted as "
		    "launched and are NOT computed; this run is not a result "
		    "of computing\n");
	}
	return (1);
}

/*
 * The local memory a launch asks for (the QMD's low and high sizes), and what
 * the card does without a place for it: the threads' local accesses go to
 * the area the methods named, and an area that was never set, or is smaller
 * than the device's resident threads need, is addressed where nothing is
 * mapped.  The card faults the channel (the MMU fault); so does the fake.
 * The area the device needs is the library's own arithmetic over the device's
 * own warps, SMs and TPCs (nvrm_lmem_size_for), so a library that sizes the
 * area wrongly is caught here and not only on a card.
 */
static int
lmem_ok(nvrm_bchan *b, const nvrm_qmd_layout *l, const uint32_t *q)
{
	nvrm_lmem_size sz;
	uint64_t per_thread, last;
	uint8_t byte;

	per_thread = (nvrm_qmd_get(q, l->local_low) +
	    nvrm_qmd_get(q, l->local_high)) << l->local_shift;
	if (per_thread == 0)
		return (RUN_OK);
	if (b->lmem_va == 0 ||
	    !nvrm_fake_chan_lmem_size(b, (uint32_t)per_thread, &sz) ||
	    b->lmem_tpc_bytes < sz.per_tpc) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_MMU);
		return (RUN_BAD);
	}
	/* the last byte the resident threads of the last TPC address */
	last = b->lmem_va + sz.total - 1;
	return (nvrm_fake_chan_gpu_read(b, last, &byte, sizeof(byte)) == 0 ?
	    RUN_OK : RUN_BAD);
}

/*
 * The compute launch: read the QMD, check it and run the one kernel the fake
 * knows.  A QMD the hardware would refuse faults the channel, with the
 * unsupported-method error.
 */
static int
compute_launch(nvrm_bchan *b, const nvrm_cs_class *row)
{
	const nvrm_qmd_layout *l = row->layout;
	uint32_t q[NVRM_QMD_DWORDS], cb[(NVRM_CB0_PARAMS + 12) / 4];
	uint8_t code[sizeof(nvrm_fake_store_const_code)];
	uint64_t prog, cb_addr, target;
	uint32_t value;

	if (!b->shared_win || !b->local_win) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	/* SEND_PCAS_A holds the address shifted by 8: the QMD is 256-byte
	 * aligned by construction.  An address that is not mapped faults the
	 * channel in gpu_read(). */
	if (nvrm_fake_chan_gpu_read(b, b->pcas_qmd, q, row->qmd_bytes) != 0)
		return (RUN_BAD);
	if (lmem_ok(b, l, q) != RUN_OK)
		return (RUN_BAD);
	prog = (nvrm_qmd_get(q, l->program_lo) |
	    (nvrm_qmd_get(q, l->program_hi) <<
	    NVRM_WORD_BITS)) <<
	    l->program_shift;
	if (!qmd_ok(row, q, prog)) {
		nvrm_fake_chan_raise_fault(b, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
		return (RUN_BAD);
	}
	if (nvrm_fake_chan_gpu_read(b, prog, code, sizeof(code)) != 0)
		return (RUN_BAD);
	/* the cache fills on a miss and serves a hit, stale or not */
	if (!b->icache_valid || b->icache_va != prog) {
		memcpy(b->icache, code, sizeof(code));
		b->icache_va = prog;
		b->icache_valid = 1;
	}
	if (memcmp(b->icache, nvrm_fake_store_const_code,
	    sizeof(b->icache)) != 0) {
		if (!nvrm_fake_foreign_kernels()) {
			nvrm_fake_chan_raise_fault(b,
			    NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
			return (RUN_BAD);
		}
		/* counted as launched, nothing computed */
		b->counts.launches++;
		b->counts.foreign_launches++;
		nvrm_fake_chan_progress();
		return (RUN_OK);
	}
	cb_addr = (nvrm_qmd_get(q, l->cb_lo) |
	    (nvrm_qmd_get(q, l->cb_hi) <<
	    NVRM_WORD_BITS)) <<
	    l->cb_shift;
	if (nvrm_fake_chan_gpu_read(b, cb_addr, cb, sizeof(cb)) != 0)
		return (RUN_BAD);
	target = (uint64_t)cb[NVRM_CB0_PARAMS / 4] |
	    ((uint64_t)cb[NVRM_CB0_PARAMS / 4 + 1] << NVRM_WORD_BITS);
	value = cb[NVRM_CB0_PARAMS / 4 + 2];
	if (nvrm_fake_chan_gpu_write(b, target, &value, sizeof(value)) != 0)
		return (RUN_BAD);
	b->counts.launches++;
	nvrm_fake_chan_progress();
	return (RUN_OK);
}

static int
is_lmem_method(unsigned off)
{
	return (off == NVRM_CMTHD_LOCAL_MEMORY_A ||
	    off == NVRM_CMTHD_LOCAL_MEMORY_B ||
	    (off >= NVRM_CMTHD_LOCAL_MEMORY_NON_THROTTLED_A &&
	    off <= NVRM_CMTHD_LOCAL_MEMORY_NON_THROTTLED_C));
}

/* The methods that name the local memory area: its address and the bytes of
 * it for each TPC, in two words each (the upper part first). */
static void
lmem_method(nvrm_bchan *b, unsigned off, uint32_t data)
{
	switch (off) {
	case NVRM_CMTHD_LOCAL_MEMORY_A:
		b->lmem_va = (b->lmem_va & NVRM_WORD_MASK) |
		    ((uint64_t)data << NVRM_WORD_BITS);
		break;
	case NVRM_CMTHD_LOCAL_MEMORY_B:
		b->lmem_va = (b->lmem_va & ~(uint64_t)NVRM_WORD_MASK) | data;
		break;
	case NVRM_CMTHD_LOCAL_MEMORY_NON_THROTTLED_A:
		b->lmem_tpc_bytes = (b->lmem_tpc_bytes & NVRM_WORD_MASK) |
		    ((uint64_t)data << NVRM_WORD_BITS);
		break;
	case NVRM_CMTHD_LOCAL_MEMORY_NON_THROTTLED_B:
		b->lmem_tpc_bytes = (b->lmem_tpc_bytes &
		    ~(uint64_t)NVRM_WORD_MASK) | data;
		break;
	default:	/* NON_THROTTLED_C: the SM count, not modelled */
		break;
	}
}

int
nvrm_fake_chan_compute_method(nvrm_bchan *b, unsigned off, uint32_t data)
{
	const nvrm_cs_class *row = nvrm_cs_class_find(b->granted[NVRM_SUBCH_COMPUTE]);
	switch (off) {
	case NVRM_CMTHD_SHARED_WINDOW_A:
	case NVRM_CMTHD_SHARED_WINDOW_B:
		b->shared_win = 1;
		return (RUN_OK);
	case NVRM_CMTHD_LOCAL_WINDOW_A:
	case NVRM_CMTHD_LOCAL_WINDOW_B:
		b->local_win = 1;
		return (RUN_OK);
	case NVRM_CMTHD_INVALIDATE_SHADER_CACHES:
		if ((data & NVRM_INVALIDATE_SHADER_INSTRUCTION) != 0) {
			b->icache_valid = 0;
			b->counts.icache_invals++;
		}
		return (RUN_OK);
	case NVRM_CMTHD_SEND_PCAS_A:
		b->pcas_qmd = (uint64_t)data << NVRM_PCAS_QMD_SHIFT;
		return (RUN_OK);
	case NVRM_CMTHD_SEND_SIGNALING_PCAS_B:
	case NVRM_CMTHD_SEND_SIGNALING_PCAS2_B:
		if (off == row->signal_method && data == row->signal_data)
			return (compute_launch(b, row));
		b->counts.ignored++;
		return (RUN_OK);
	default:
		if (is_lmem_method(off))
			lmem_method(b, off, data);
		else
			b->counts.ignored++;
		break;
	}
	return (RUN_OK);
}
