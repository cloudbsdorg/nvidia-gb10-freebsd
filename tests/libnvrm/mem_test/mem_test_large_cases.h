/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_large_cases.h - the memory of a fake GPU is the size of its
 * profile, and an allocation is reserved and not touched: the host pays for
 * a page when something writes it.  Included by mem_test.c.
 */

#include <sys/resource.h>

enum { LARGE_UNTOUCHED_MAX_KB = 64 * 1024, KIB_PER_MIB = 1024 };

static long
max_rss_kb(void)
{
	struct rusage ru;

	CHECK_EQ(getrusage(RUSAGE_SELF, &ru), 0);
	return (ru.ru_maxrss);
}

/* 257 MiB (one MiB past the old pool) and 2 GiB on the unified profile
 * (128 GiB of shared memory); more than the profile has is refused. */
static void
test_large_unified(void)
{
	nvrm_mem_params p = { 0, NVRM_MEM_SYSMEM, 0, 0, 0, 0, 0, 0, 0 };
	nvrm_client *cl;
	nvrm_mem *m = NULL, *big = NULL;
	long before;

	setup("unified", NULL);
	cl = open_client(0, 0, 0);
	before = max_rss_kb();
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 257ULL << 20, 0);
	big = alloc_mem(cl, NVRM_MEM_SYSMEM, 2ULL << 30, 0);
	/* nothing was written: the host did not pay for 2 GiB */
	CHECK(max_rss_kb() - before < LARGE_UNTOUCHED_MAX_KB);
	nvrm_mem_free(big);
	nvrm_mem_free(m);
	p.bytes = 129ULL << 30;
	CHECK(nvrm_mem_alloc(cl, &p, &big) != NVRM_OK);
	nvrm_client_close(cl);
	teardown();
}

/* The video memory of the discrete profile is its 16 GiB, not a cap of the
 * fake: one allocation of 4 GiB works, one of 17 GiB does not. */
static void
test_large_discrete(void)
{
	nvrm_mem_params p = { 0, NVRM_MEM_VRAM, 0, 0, 0, 0, 0, 0, 0 };
	nvrm_client *cl;
	nvrm_mem *m = NULL, *big = NULL;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 4ULL << 30, 0);
	nvrm_mem_free(m);
	p.bytes = 17ULL << 30;
	CHECK(nvrm_mem_alloc(cl, &p, &big) != NVRM_OK);
	nvrm_client_close(cl);
	teardown();
}
