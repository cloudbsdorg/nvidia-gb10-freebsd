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
#include <stdio.h>
#include <string.h>

#include "nvrm_cs.h"
#include "nvrm_methods.h"
#include "nvrm_qmd.h"

/* The shared memory configurations of one SM, in KiB.  The QMD names the
 * smallest one that holds the block's shared memory, the one for the blocks
 * an SM can hold and the largest. */
static const uint32_t smem_config_kib[] = { 0, 8, 16, 32, 64, 100 };
/* Without a limit from the device: the warps a multiprocessor of the parts
 * these classes serve holds, and the blocks (the GB10 and GB20x rows of the
 * family table, nvrm_table.c). */
#define DEFAULT_WARPS_PER_MP	48
#define DEFAULT_BLOCKS_PER_MP	24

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
	unsigned warps, per_sm, i, lo, target, max_warps, max_blocks;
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
	    (k->code_va >> NVRM_QMD_PROGRAM_SHIFT) & NVRM_WORD_MASK);
	nvrm_qmd_set(q, NVRM_QMD_F_PROGRAM_ADDRESS_UPPER,
	    k->code_va >> (NVRM_QMD_PROGRAM_SHIFT + NVRM_WORD_BITS));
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
	max_warps = k->max_warps_per_mp != 0 ? k->max_warps_per_mp :
	    DEFAULT_WARPS_PER_MP;
	max_blocks = k->max_blocks_per_mp != 0 ? k->max_blocks_per_mp :
	    DEFAULT_BLOCKS_PER_MP;
	/* a block has at most 32 warps; an SM holds at least one block */
	per_sm = max_warps / warps;
	if (per_sm > max_blocks)
		per_sm = max_blocks;
	if (per_sm == 0)
		per_sm = 1;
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
		    a & NVRM_WORD_MASK);
		nvrm_qmd_set(q, NVRM_QMD_CBUF_ADDR_UPPER(c->index), a >> NVRM_WORD_BITS);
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
launch_words_v5(uint32_t cls, unsigned s, uint64_t qmd_va, unsigned flags,
    uint32_t *w)
{
	unsigned n = 0;

	w[n++] = nvrm_method_header(s, NVRM_MTHD_SET_OBJECT, 1,
	    NVRM_MTHD_OP_INC);
	w[n++] = cls & NVRM_SET_OBJECT_CLASS_MASK;	/* ENGINE_ID 0 */
	w[n++] = nvrm_method_header(s, NVRM_CMTHD_SHARED_WINDOW_A, 2,
	    NVRM_MTHD_OP_INC);
	w[n++] = (uint32_t)(NVRM_SHARED_WINDOW_BASE >> NVRM_WORD_BITS);
	w[n++] = (uint32_t)NVRM_SHARED_WINDOW_BASE;
	w[n++] = nvrm_method_header(s, NVRM_CMTHD_LOCAL_WINDOW_A, 2,
	    NVRM_MTHD_OP_INC);
	w[n++] = (uint32_t)(NVRM_LOCAL_WINDOW_BASE >> NVRM_WORD_BITS);
	w[n++] = (uint32_t)NVRM_LOCAL_WINDOW_BASE;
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
	w[n++] = nvrm_method_immd(s, NVRM_CMTHD_SEND_SIGNALING_PCAS2_B,
	    NVRM_PCAS_INVALIDATE_COPY_SCHEDULE);
	w[n++] = nvrm_method_immd(s, NVRM_CMTHD_WAIT_FOR_IDLE, 0);
	return (n);
}

static const uint32_t qmd5_classes[] = { NVRM_QMD_CLASS_A, NVRM_QMD_CLASS_B };

static const nvrm_cs_class cs_classes[] = {
	{
		.name = "QMD 5.0",
		.classes = qmd5_classes,
		.nclasses = nitems(qmd5_classes),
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
	unsigned i, j;

	/* the row whose list holds cls: the classes in it, not the ones
	 * between them
	 * Time: O(rows * classes).  Space: O(1). */
	for (i = 0; i < nitems(cs_classes); i++)
		for (j = 0; j < cs_classes[i].nclasses; j++)
			if (cs_classes[i].classes[j] == cls)
				return (&cs_classes[i]);
	return (NULL);
}

/* The table lists its classes in ascending order, row after row: the lowest
 * class is the first of the first row and the highest is the last of the
 * last (the tests pin both). */
uint32_t
nvrm_cs_class_lowest(void)
{
	return (cs_classes[0].classes[0]);
}

uint32_t
nvrm_cs_class_highest(void)
{
	const nvrm_cs_class *last = &cs_classes[nitems(cs_classes) - 1];

	return (last->classes[last->nclasses - 1]);
}

void
nvrm_cs_class_list(char *buf, size_t len)
{
	size_t n = 0;
	unsigned i, j;
	int r;	/* a negative count is a huge size_t below: cut like the rest */

	if (len == 0)
		return;
	buf[0] = '\0';
	/* Time: O(rows * classes).  Space: O(1). */
	for (i = 0; i < nitems(cs_classes); i++) {
		for (j = 0; j < cs_classes[i].nclasses; j++) {
			r = snprintf(buf + n, len - n, "%s0x%04x",
			    n == 0 ? "" : ", ", cs_classes[i].classes[j]);
			/* cut to fit: what fitted is in buf, terminated */
			if ((size_t)r >= len - n)
				return;
			n += (size_t)r;
		}
	}
}
