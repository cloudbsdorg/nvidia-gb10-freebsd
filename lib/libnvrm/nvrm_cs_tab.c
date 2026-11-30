/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_cs_tab.c - the table of compute classes the launch path knows (data,
 * like nvrm_table.c: the one place of the launch path that names chips and
 * classes).
 *
 * The row below serves the Blackwell compute classes, BLACKWELL_COMPUTE_A
 * (0xCDC0) and BLACKWELL_COMPUTE_B (0xCEC0): QMD version 5.0 and the launch
 * sequence NVK's dispatch uses for them (SET_OBJECT, the two memory windows,
 * the scheduler cache invalidate, SEND_PCAS_A, SEND_SIGNALING_PCAS2_B,
 * WAIT_FOR_IDLE).  The values are those of the MIT-licensed class headers
 * (clc3c0.h, clc6c0.h, clcec0.h) and of the QMDV05_00 layout (nvrm_qmd.h).  A
 * Volta-and-later class has no program region to set (the QMD carries the
 * program's address); local memory is not set up here (a kernel that needs
 * it is refused by the core).
 */
#include <sys/param.h>

#include <stdint.h>
#include <string.h>

#include "nvrm_cs.h"
#include "nvrm_methods.h"
#include "nvrm_qmd.h"

/* The shared memory configurations of one SM, in KiB.  The QMD names the
 * smallest one that holds the block's shared memory, the one for the blocks
 * an SM can hold and the largest. */
static const uint32_t smem_config_kib[] = { 0, 8, 16, 32, 64, 100 };
#define MAX_WARPS_PER_SM	48

/* Smallest configuration (in the table's order) that holds bytes * blocks
 * of shared memory; the largest one when none does. */
static unsigned
smem_pick(uint32_t bytes, unsigned blocks)
{
	unsigned i, last = nitems(smem_config_kib) - 1;
	uint64_t want;

	if (bytes != 0) {
		unsigned fit = (smem_config_kib[last] * 1024U) / bytes;

		if (fit < blocks)
			blocks = fit;
	}
	want = (uint64_t)bytes * blocks;
	/* blocks was cut to what the largest configuration holds, so the
	 * largest always fits: the loop stops before it.
	 * Time: O(the configurations).  Space: O(1). */
	for (i = 0; i < last; i++)
		if ((uint64_t)smem_config_kib[i] * 1024U >= want)
			return (i);
	return (last);
}

/* The hardware's code for a configuration of KiB: KiB / 4 + 1. */
static uint32_t
smem_hw(unsigned idx)
{
	return (smem_config_kib[idx] / 4 + 1);
}

static void
build_qmd_v5(const nvrm_compute_desc *k, uint32_t *q)
{
	unsigned warps, per_sm, i, lo, target;
	uint32_t smem;

	/* the header: version 5.0, a CTA grid, the group NVIDIA's stack uses */
	nvrm_qmd_set(q, NVRM_QMD_F_MAJOR_VERSION, NVRM_QMD_VERSION_MAJOR);
	nvrm_qmd_set(q, NVRM_QMD_F_MINOR_VERSION, NVRM_QMD_VERSION_MINOR);
	nvrm_qmd_set(q, NVRM_QMD_F_API_VISIBLE_CALL_LIMIT, 1);	/* NO_CHECK */
	nvrm_qmd_set(q, NVRM_QMD_F_SAMPLER_INDEX, 0);		/* INDEPENDENTLY */
	nvrm_qmd_set(q, NVRM_QMD_F_QMD_TYPE, NVRM_QMD_TYPE_GRID_CTA);
	nvrm_qmd_set(q, NVRM_QMD_F_QMD_GROUP_ID, NVRM_QMD_GROUP_ID);
	/* the program and the shape of a block and of the grid */
	nvrm_qmd_set(q, NVRM_QMD_F_PROGRAM_ADDRESS_LOWER,
	    (k->code_va >> NVRM_QMD_PROGRAM_SHIFT) & 0xffffffffULL);
	nvrm_qmd_set(q, NVRM_QMD_F_PROGRAM_ADDRESS_UPPER,
	    k->code_va >> (NVRM_QMD_PROGRAM_SHIFT + 32));
	nvrm_qmd_set(q, NVRM_QMD_F_THREADS_X, k->block[0]);
	nvrm_qmd_set(q, NVRM_QMD_F_THREADS_Y, k->block[1]);
	nvrm_qmd_set(q, NVRM_QMD_F_THREADS_Z, k->block[2]);
	nvrm_qmd_set(q, NVRM_QMD_F_GRID_WIDTH, k->grid[0]);
	nvrm_qmd_set(q, NVRM_QMD_F_GRID_HEIGHT, k->grid[1]);
	nvrm_qmd_set(q, NVRM_QMD_F_GRID_DEPTH, k->grid[2]);
	nvrm_qmd_set(q, NVRM_QMD_F_REGISTER_COUNT, k->num_gprs);
	nvrm_qmd_set(q, NVRM_QMD_F_BARRIER_COUNT, k->barriers);
	/* shared memory: the size in units of 128 bytes (rounded up to 256),
	 * and the SM configurations as NAK picks them (smallest that holds
	 * one block, the one for the blocks an SM can hold, the largest) */
	smem = (k->smem_bytes + 0xffU) & ~0xffU;
	nvrm_qmd_set(q, NVRM_QMD_F_SHARED_SIZE, smem >> NVRM_QMD_SHARED_SHIFT);
	warps = (unsigned)((k->block[0] * k->block[1] * k->block[2] + 31U) / 32U);
	per_sm = MAX_WARPS_PER_SM / warps;	/* a block has at most 32 warps */
	lo = smem_pick(smem, 1);
	target = smem_pick(smem, per_sm);
	nvrm_qmd_set(q, NVRM_QMD_F_MIN_SM_CONFIG, smem_hw(lo));
	nvrm_qmd_set(q, NVRM_QMD_F_TARGET_SM_CONFIG, smem_hw(target));
	nvrm_qmd_set(q, NVRM_QMD_F_MAX_SM_CONFIG,
	    smem_hw(nitems(smem_config_kib) - 1));
	/* the constant buffers */
	/* Time: O(ncbufs).  Space: O(1). */
	for (i = 0; i < k->ncbufs; i++) {
		const nvrm_compute_cbuf *c = &k->cbufs[i];
		uint64_t a = c->va >> NVRM_QMD_CBUF_ADDR_SHIFT;

		nvrm_qmd_set(q, NVRM_QMD_CBUF_ADDR_LOWER(c->index),
		    a & 0xffffffffULL);
		nvrm_qmd_set(q, NVRM_QMD_CBUF_ADDR_UPPER(c->index), a >> 32);
		nvrm_qmd_set(q, NVRM_QMD_CBUF_SIZE(c->index),
		    c->size >> NVRM_QMD_CBUF_SIZE_SHIFT);
		nvrm_qmd_set(q, NVRM_QMD_CBUF_VALID(c->index), 1);
	}
}

/* The pushbuffer of a launch: bind the compute class to its subchannel, set
 * the two windows, invalidate the scheduler caches, point the launch at the
 * QMD, schedule it, and wait for the engine to go idle.  Returns the number
 * of dwords. */
static unsigned
launch_words_v5(uint32_t cls, unsigned s, uint64_t qmd_va, uint32_t *w)
{
	unsigned n = 0;

	w[n++] = nvrm_method_header(s, NVRM_MTHD_SET_OBJECT, 1,
	    NVRM_MTHD_OP_INC);
	w[n++] = cls & 0xffffU;			/* CLASS_ID 15:0, ENGINE_ID 0 */
	w[n++] = nvrm_method_header(s, NVRM_CMTHD_SHARED_WINDOW_A, 2,
	    NVRM_MTHD_OP_INC);
	w[n++] = (uint32_t)(NVRM_SHARED_WINDOW_BASE >> 32);
	w[n++] = (uint32_t)NVRM_SHARED_WINDOW_BASE;
	w[n++] = nvrm_method_header(s, NVRM_CMTHD_LOCAL_WINDOW_A, 2,
	    NVRM_MTHD_OP_INC);
	w[n++] = (uint32_t)(NVRM_LOCAL_WINDOW_BASE >> 32);
	w[n++] = (uint32_t)NVRM_LOCAL_WINDOW_BASE;
	w[n++] = nvrm_method_immd(s, NVRM_CMTHD_INVALIDATE_SKED_CACHES, 0);
	w[n++] = nvrm_method_header(s, NVRM_CMTHD_SEND_PCAS_A, 1,
	    NVRM_MTHD_OP_INC);
	w[n++] = (uint32_t)(qmd_va >> 8);
	w[n++] = nvrm_method_immd(s, NVRM_CMTHD_SEND_SIGNALING_PCAS2_B,
	    NVRM_PCAS_INVALIDATE_COPY_SCHEDULE);
	w[n++] = nvrm_method_immd(s, NVRM_CMTHD_WAIT_FOR_IDLE, 0);
	return (n);
}

static const nvrm_cs_class cs_classes[] = {
	{
		.name = "QMD 5.0",
		.first_class = NVRM_QMD_FIRST_CLASS,
		.last_class = NVRM_QMD_LAST_CLASS,
		.qmd_major = NVRM_QMD_VERSION_MAJOR,
		.qmd_minor = NVRM_QMD_VERSION_MINOR,
		.qmd_bytes = NVRM_QMD_BYTES,
		.launch_words = launch_words_v5,
		.build_qmd = build_qmd_v5,
	},
};

const nvrm_cs_class *
nvrm_cs_class_find(uint32_t cls)
{
	unsigned i;

	/* the row whose range holds cls
	 * Time: O(rows).  Space: O(1). */
	for (i = 0; i < nitems(cs_classes); i++)
		if (cls >= cs_classes[i].first_class &&
		    cls <= cs_classes[i].last_class)
			return (&cs_classes[i]);
	return (NULL);
}

uint32_t
nvrm_cs_class_lowest(void)
{
	return (cs_classes[0].first_class);
}

uint32_t
nvrm_cs_class_highest(void)
{
	return (cs_classes[nitems(cs_classes) - 1].last_class);
}
