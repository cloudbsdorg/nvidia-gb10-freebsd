/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sm_limits_tuning_test.c - the second place for the limits of a
 * multiprocessor: the tuning guides of NVIDIA's CUDA documentation (v13.5,
 * "Last updated on Dec 03, 2026"), section "Occupancy" of each, read on
 * 2026-12-29.  sm_limits_test.c checks the family rows against the tables
 * of the Programming Guide (appendix Compute Capabilities, v13.5, "Last
 * updated on Oct 31, 2026"); this one against a different document of the
 * same company, so that a misread column of one table cannot pass alone.
 *
 *   Turing Tuning Guide 1.4.1.3: "The maximum number of concurrent warps
 *     per SM is 32 on Turing (versus 64 on Volta)." and "The maximum number
 *     of thread blocks per SM is 16."
 *   Ampere Tuning Guide 1.4.1.1: 48 concurrent warps "for compute
 *     capability 8.6" and "16 for GPUs with compute capability 8.6".
 *   Blackwell Tuning Guide 1.4.1.1: "The maximum number of concurrent warps
 *     per SM is 64 for compute capability 10.0 and 48 for compute
 *     capability 12.0." and "The maximum number of thread blocks per SM is
 *     32 for devices of compute capability 10.0 and 12.0."; shared memory
 *     capacity per SM 228 KB and per block 227 KB for 10.0, 99 KB per block
 *     for 12.0.
 *
 * THE TWO DOCUMENTS DISAGREE for compute capability 12.0: the Programming
 * Guide table (column 12.x) has 24 resident blocks per SM, the Blackwell
 * Tuning Guide has 32.  The row of the library (GB20x) follows the
 * Programming Guide, and so does this test; the disagreement is stated here
 * and a launch on a card decides (a launch of one-warp blocks with
 * shared memory is where 24 and 32 differ in the launch layout).
 */
#include <stdint.h>
#include <stdio.h>

#include "nvrm_internal.h"
#include "nvrm_chip.h"
#include "t.h"
#include "fault_calloc.h"

#define KIB	1024ULL

struct tuning {
	uint32_t cls_compute;
	const char *family, *cc;
	unsigned warps, blocks;
	uint64_t per_block, per_sm;	/* 0: the guide says nothing */
};

static const struct tuning tuning[] = {
	{ 0xC5C0, "TU10x", "7.5", 32, 16, 0, 0 },
	{ 0xC7C0, "GA10x", "8.6", 48, 16, 0, 0 },
	{ 0xCDC0, "GB10x", "10.0", 64, 32, 227 * KIB, 228 * KIB },
	/* 12.0: warps and the shared memory per block agree with the
	 * Programming Guide; the blocks do not (32 here, 24 there): the
	 * row has 24, the test checks the row against the Programming Guide
	 * for the blocks and against this guide for the rest. */
	{ 0xCEC0, "GB20x", "12.0", 48, 24, 99 * KIB, 0 },
};

static const nvrm_family *
family_of(uint32_t cls)
{
	const nvrm_family *rows;
	unsigned n, i;

	rows = nvrm_family_rows(&n);
	for (i = 0; i < n; i++)
		if (rows[i].cls_compute == cls)
			return (&rows[i]);
	return (NULL);
}

int
main(void)
{
	unsigned i;

	for (i = 0; i < sizeof(tuning) / sizeof(tuning[0]); i++) {
		const struct tuning *t = &tuning[i];
		const nvrm_family *f = family_of(t->cls_compute);

		CHECK(f != NULL);
		if (f == NULL)
			continue;
		CHECK_STR(f->name, t->family);
		CHECK_EQ(f->max_warps_per_mp, t->warps);
		CHECK_EQ(f->max_blocks_per_mp, t->blocks);
		if (t->per_block != 0)
			CHECK_EQ(f->max_smem_per_wg, t->per_block);
	}
	return (t_done("sm_limits_tuning_test"));
}
