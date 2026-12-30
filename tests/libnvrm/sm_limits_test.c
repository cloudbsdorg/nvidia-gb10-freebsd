/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sm_limits_test.c - the limits of a multiprocessor each chip family carries
 * (resident warps, resident blocks, shared memory per block and per
 * multiprocessor) against the tables of NVIDIA's CUDA Programming Guide,
 * appendix "Compute Capabilities" (the tables "Device and Streaming
 * Multiprocessor (SM) Information per Compute Capability" and "Memory
 * Information per Compute Capability", read from the page of the guide
 * served on 2026-12-29).  The GB10 system chip is a GB20B part (compute
 * capability 12.1): it is in the GB20x family, with the 12.x column.  The
 * GB10x family is the GB100 part (compute capability 10.0).
 * Built with the library sources; run: sm_limits_test.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "nvrm_internal.h"
#include "nvrm_chip.h"
#include "t.h"
#include "fault_calloc.h"

#define KIB	1024ULL

/* One column of the tables: the compute class the family serves, and what
 * the column says. */
#define MAX_CONFIGS	10

struct column {
	uint32_t cls_compute;
	const char *family, *cc;
	unsigned warps, blocks;
	uint64_t per_block, per_sm;	/* bytes */
	/* The shared memory capacities of the SM (KiB), as the guide lists
	 * them for the column, 0 ended (the zero capacity is no entry); and
	 * the ones the family row leaves out because the public info list
	 * holds NVRM_MAX_SMEM entries. */
	unsigned configs[MAX_CONFIGS];
	unsigned omitted[MAX_CONFIGS];
};

/* Maximum resident warps and blocks per SM, shared memory per thread block
 * and per SM, in the columns 7.5, 8.0, 8.6 and 8.7, 8.9, 10.0, 12.x. */
static const struct column columns[] = {
	{ 0xC5C0, "TU10x", "7.5", 32, 16, 64 * KIB, 64 * KIB,
	    { 32, 64 }, { 0 } },
	{ 0xC6C0, "GA10x", "8.0", 64, 32, 163 * KIB, 164 * KIB,
	    { 8, 16, 32, 64, 100, 132, 164 }, { 0 } },
	{ 0xC7C0, "GA10x", "8.6 and 8.7", 48, 16, 99 * KIB, 100 * KIB,
	    { 8, 16, 32, 64, 100 }, { 0 } },
	{ 0xC9C0, "AD10x", "8.9", 48, 24, 99 * KIB, 100 * KIB,
	    { 8, 16, 32, 64, 100 }, { 0 } },
	{ 0xCBC0, "GH100", "9.0", 64, 32, 227 * KIB, 228 * KIB,
	    { 8, 16, 32, 64, 100, 132, 164, 196, 228 }, { 196 } },
	{ 0xCDC0, "GB10x", "10.0", 64, 32, 227 * KIB, 228 * KIB,
	    { 8, 16, 32, 64, 100, 132, 164, 196, 228 }, { 196 } },
	{ 0xCEC0, "GB20x", "12.x", 48, 24, 99 * KIB, 100 * KIB,
	    { 8, 16, 32, 64, 100 }, { 0 } },
};

static uint64_t
largest_config(const nvrm_family *f)
{
	uint64_t best = 0;
	unsigned i;

	for (i = 0; i < NVRM_MAX_SMEM; i++)
		if (f->sm_smem_sizes[i] > best)
			best = f->sm_smem_sizes[i];
	return (best);
}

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

static int
in_list(const unsigned *list, uint64_t kib)
{
	unsigned i;

	for (i = 0; i < MAX_CONFIGS && list[i] != 0; i++)
		if (list[i] == kib)
			return (1);
	return (0);
}

/* Every configuration the row asks the hardware for is one the guide names
 * for the column, and every one the guide names is in the row unless the
 * column says why it is not. */
static void
check_configs(const struct column *c, const nvrm_family *f)
{
	unsigned i;

	for (i = 0; i < NVRM_MAX_SMEM && f->sm_smem_sizes[i] != 0; i++) {
		uint64_t kib = f->sm_smem_sizes[i] / KIB;

		if (!in_list(c->configs, kib))
			printf("FAIL %s (cc %s): the row has %ju KiB, which "
			    "the guide does not name\n", c->family, c->cc,
			    (uintmax_t)kib);
		CHECK(in_list(c->configs, kib));
		CHECK(i == 0 || f->sm_smem_sizes[i] > f->sm_smem_sizes[i - 1]);
	}
	for (i = 0; i < MAX_CONFIGS && c->configs[i] != 0; i++) {
		int found = 0;
		unsigned j;

		for (j = 0; j < NVRM_MAX_SMEM; j++)
			if (f->sm_smem_sizes[j] / KIB == c->configs[i] &&
			    f->sm_smem_sizes[j] != 0)
				found = 1;
		if (!found && !in_list(c->omitted, c->configs[i]))
			printf("FAIL %s (cc %s): the guide names %u KiB and "
			    "the row has not\n", c->family, c->cc,
			    c->configs[i]);
		CHECK(found || in_list(c->omitted, c->configs[i]));
	}
}

int
main(void)
{
	unsigned i;

	for (i = 0; i < sizeof(columns) / sizeof(columns[0]); i++) {
		const struct column *c = &columns[i];
		const nvrm_family *f = family_of(c->cls_compute);

		CHECK(f != NULL);
		if (f == NULL)
			continue;
		if (f->max_warps_per_mp != c->warps ||
		    f->max_blocks_per_mp != c->blocks ||
		    f->max_smem_per_wg != c->per_block ||
		    largest_config(f) != c->per_sm)
			printf("FAIL %s (cc %s): warps %ju blocks %ju per block "
			    "%ju per SM %ju; the guide has %u, %u, %ju, %ju\n",
			    c->family, c->cc, (uintmax_t)f->max_warps_per_mp,
			    (uintmax_t)f->max_blocks_per_mp,
			    (uintmax_t)f->max_smem_per_wg,
			    (uintmax_t)largest_config(f), c->warps, c->blocks,
			    (uintmax_t)c->per_block, (uintmax_t)c->per_sm);
		CHECK_STR(f->name, c->family);
		CHECK_EQ(f->max_warps_per_mp, c->warps);
		CHECK_EQ(f->max_blocks_per_mp, c->blocks);
		CHECK_EQ(f->max_smem_per_wg, c->per_block);
		CHECK_EQ(largest_config(f), c->per_sm);
		check_configs(c, f);
	}
	return (t_done("sm_limits_test"));
}
