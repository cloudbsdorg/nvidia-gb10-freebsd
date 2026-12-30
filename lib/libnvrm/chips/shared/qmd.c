/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The common compute encoder. Mesa NAK qmd.rs (MIT), fill_qmd and
 * gv100_get_hw_smem_sizes. All supported classes take a code address
 * without a graphics header (NVK nvk_shader_get_hdr_size).
 */
#include "nvrm_chip.h"
#include "qmd_layout.h"

#define SM_CONFIG_UNIT	(4U * 1024)
#define SMEM_ALIGNMENT	256U
#define WARP_THREADS	32U
#define CB_STRIDE_BITS	64U

const nvrm_family *
nvrm_cs_family(uint32_t cls)
{
	unsigned n;
	const nvrm_family *families = nvrm_family_rows(&n);

	for (unsigned i = 0; i < n; i++)
		if (families[i].cls_compute == cls)
			return (&families[i]);
	return (NULL);
}

/* Configurations are ascending. Zero bytes uses the implicit zero KiB
 * configuration. The hardware code is the size in 4 KiB units plus one. */
static unsigned
smem_pick(const uint64_t *sizes, unsigned last, unsigned bytes, unsigned blocks)
{
	unsigned i;

	if (bytes == 0)
		return (1);
	blocks = MIN(blocks, sizes[last] / bytes);
	for (i = 0; i < last; i++)
		if (sizes[i] >= (uint64_t)bytes * blocks)
			break;
	return (sizes[i] / SM_CONFIG_UNIT + 1);
}

static void
set_shared(const nvrm_qmd_layout *l, const nvrm_family *f,
    const nvrm_compute_desc *k, uint32_t *q)
{
	const uint64_t *sizes = f->sm_smem_sizes;
	unsigned last = 0, bytes = roundup2(k->smem_bytes, SMEM_ALIGNMENT);
	unsigned warps = howmany(k->block[0] * k->block[1] * k->block[2],
	    WARP_THREADS);
	unsigned max_warps = k->max_warps_per_mp != 0 ?
	    k->max_warps_per_mp : f->max_warps_per_mp;
	unsigned blocks = k->max_blocks_per_mp != 0 ?
	    k->max_blocks_per_mp : f->max_blocks_per_mp;

	for (unsigned i = 1; i < NVRM_MAX_SMEM; i++)
		if (sizes[i] != 0)
			last = i;
	blocks = MAX(1U, MIN(blocks, max_warps / warps));
	nvrm_qmd_set(q, l->shared, bytes >> l->shared_shift);
	nvrm_qmd_set(q, l->min_sm, smem_pick(sizes, last, bytes, 1));
	nvrm_qmd_set(q, l->target_sm, smem_pick(sizes, last, bytes, blocks));
	nvrm_qmd_set(q, l->max_sm, sizes[last] / SM_CONFIG_UNIT + 1);
}

static void
set_cb(const nvrm_qmd_layout *l, const nvrm_compute_cbuf *cb, uint32_t *q)
{
	unsigned i = cb->index;
	uint64_t addr = cb->va >> l->cb_shift;

	nvrm_qmd_set(q, cb_field(l->cb_lo, i, CB_STRIDE_BITS),
	    addr & NVRM_WORD_MASK);
	nvrm_qmd_set(q, cb_field(l->cb_hi, i, CB_STRIDE_BITS),
	    addr >> NVRM_WORD_BITS);
	nvrm_qmd_set(q, cb_field(l->cb_size, i, CB_STRIDE_BITS),
	    cb->size >> NVRM_QMD_CBUF_SIZE_SHIFT);
	nvrm_qmd_set(q, cb_field(l->cb_valid, i, l->valid_stride), 1);
}

void
nvrm_cs_build(const nvrm_cs_class *row, uint32_t cls,
    const nvrm_compute_desc *k, uint32_t *q)
{
	const nvrm_qmd_layout *l = row->layout;
	uint64_t code = k->code_va >> l->program_shift;
	unsigned i;

	nvrm_qmd_set(q, l->major, row->qmd_major);
	nvrm_qmd_set(q, l->minor, row->qmd_minor);
	/* NO_CHECK. SAMPLER_INDEX_INDEPENDENTLY is zero in every layout. */
	nvrm_qmd_set(q, l->call_limit, 1);
	if (l->global_cache.name != NULL)
		nvrm_qmd_set(q, l->global_cache, 1);
	if (l->type.name != NULL) {
		nvrm_qmd_set(q, l->type, NVRM_QMD_TYPE_GRID_CTA);
		nvrm_qmd_set(q, l->group, NVRM_QMD_GROUP_ID);
	}
	nvrm_qmd_set(q, l->program_lo, code & NVRM_WORD_MASK);
	nvrm_qmd_set(q, l->program_hi, code >> NVRM_WORD_BITS);
	for (i = 0; i < nitems(l->grid); i++) {
		nvrm_qmd_set(q, l->grid[i], k->grid[i]);
		nvrm_qmd_set(q, l->threads[i], k->block[i]);
	}
	nvrm_qmd_set(q, l->registers, k->num_gprs);
	nvrm_qmd_set(q, l->barriers, k->barriers);
	/* the local memory of a thread, a multiple of 16 bytes (NAK qmd.rs
	 * set_slm_size); the high size stays 0 */
	nvrm_qmd_set(q, l->local_low, roundup2(k->lmem_bytes,
	    NVRM_LMEM_ALIGN) >> l->local_shift);
	set_shared(l, nvrm_cs_family(cls), k, q);
	for (i = 0; i < k->ncbufs; i++)
		set_cb(l, &k->cbufs[i], q);
}

/* The pushbuffer of a launch: bind the compute class to its subchannel, set
 * the two windows, invalidate the scheduler caches, point the launch at the
 * QMD, schedule it, and wait for the engine to go idle.  Returns the number
 * of dwords. */
unsigned
nvrm_cs_launch_words(uint32_t cls, unsigned s, uint64_t qmd_va, unsigned flags,
    const nvrm_cs_lmem *lmem, uint32_t *w)
{
	const nvrm_cs_class *row = nvrm_cs_class_find(cls);
	unsigned n = 0;

	w[n++] = nvrm_method_header(s, NVRM_MTHD_SET_OBJECT, 1,
	    NVRM_MTHD_OP_INC);
	w[n++] = cls & NVRM_SET_OBJECT_CLASS_MASK;	/* ENGINE_ID 0 */
	w[n++] = nvrm_method_header(s, NVRM_CMTHD_SHARED_WINDOW_A, 2,
	    NVRM_MTHD_OP_INC);
	w[n++] = (uint32_t)(row->shared_window >> NVRM_WORD_BITS);
	w[n++] = (uint32_t)row->shared_window;
	w[n++] = nvrm_method_header(s, NVRM_CMTHD_LOCAL_WINDOW_A, 2,
	    NVRM_MTHD_OP_INC);
	w[n++] = (uint32_t)(row->local_window >> NVRM_WORD_BITS);
	w[n++] = (uint32_t)row->local_window;
	/* the local memory area of the queue: where it is, and the bytes of it
	 * for each TPC (NVK nvk_queue.c nvk_queue_slm_state_update; the
	 * throttled pair of the classes before Volta is not here: the rows
	 * start at Turing) */
	if (lmem != NULL && lmem->va != 0) {
		w[n++] = nvrm_method_header(s, NVRM_CMTHD_LOCAL_MEMORY_A, 2,
		    NVRM_MTHD_OP_INC);
		w[n++] = (uint32_t)(lmem->va >> NVRM_WORD_BITS);
		w[n++] = (uint32_t)lmem->va;
		w[n++] = nvrm_method_header(s,
		    NVRM_CMTHD_LOCAL_MEMORY_NON_THROTTLED_A, 3,
		    NVRM_MTHD_OP_INC);
		w[n++] = (uint32_t)(lmem->bytes_per_tpc >> NVRM_WORD_BITS);
		w[n++] = (uint32_t)lmem->bytes_per_tpc;
		w[n++] = row->lmem_max_sm;
	}
	/* The caches of the shader cores are keyed by address, not by what the
	 * memory holds.  Code written where other code ran (a kernel destroyed,
	 * another made at its address) is not what they serve until the
	 * instruction cache is dropped: the launch runs the old code with the
	 * new kernel's parameters, succeeds, raises nothing and leaves the old
	 * program's result (or nothing) behind.  The constant buffer of a slot
	 * is rewritten at the same address on every launch, and the host
	 * writes the data the kernel reads: those caches are dropped on every
	 * launch, the instruction cache when the code is new.  The method
	 * waits for the engine to go idle first. */
	w[n++] = nvrm_method_immd(s, NVRM_CMTHD_INVALIDATE_SHADER_CACHES,
	    NVRM_INVALIDATE_SHADER_DATA | NVRM_INVALIDATE_SHADER_CONSTANT |
	    ((flags & NVRM_CS_LAUNCH_NEW_CODE) != 0 ?
	    NVRM_INVALIDATE_SHADER_INSTRUCTION : 0));
	w[n++] = nvrm_method_immd(s, NVRM_CMTHD_INVALIDATE_SKED_CACHES, 0);
	w[n++] = nvrm_method_header(s, NVRM_CMTHD_SEND_PCAS_A, 1,
	    NVRM_MTHD_OP_INC);
	w[n++] = (uint32_t)(qmd_va >> NVRM_PCAS_QMD_SHIFT);
	w[n++] = nvrm_method_immd(s, row->signal_method, row->signal_data);
	w[n++] = nvrm_method_immd(s, NVRM_CMTHD_WAIT_FOR_IDLE, 0);
	return (n);
}
