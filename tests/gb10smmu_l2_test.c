/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gb10smmu_l2_test.c - l2_get() of the gb10smmu module with an allocator
 * that can fail.
 *
 * contigmalloc() can return NULL even with M_WAITOK when no contiguous
 * page below the SMMU's output limit exists.  l2_get() has to turn that
 * into ENOMEM and leave the first-level entry alone; a NULL table that
 * reaches the stage-2 walk is a kernel fault.  The code under test is the
 * module's own l2_get(), taken out of driver/platform/nvidia/gb10/smmu/gb10smmu_*.c into
 * gb10smmu_l2_case.inc beside this file.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define	PAGE_SIZE	4096
typedef unsigned int u_int;

static struct {
	uint64_t	*l1;
	uint64_t	*l2[512];
} sc;

static int alloc_fails;
static int alloc_calls;

static void *
alloc_tbl(size_t size)
{
	alloc_calls++;
	if (alloc_fails)
		return (NULL);
	return (calloc(1, size));
}

static uint64_t
vtophys(void *p)
{
	return ((uint64_t)(uintptr_t)p);
}

#include "gb10smmu_l2_case.inc"

static int failures;
static int checks;

static void
check(int ok, const char *what)
{
	checks++;
	if (ok) {
		printf("ok   %s\n", what);
		return;
	}
	failures++;
	printf("FAIL %s\n", what);
}

int
main(void)
{
	static uint64_t l1[512];
	int error;

	sc.l1 = l1;

	/* Invalid: a GiB number past the first-level table. */
	alloc_calls = 0;
	error = l2_get(512);
	check(error == EINVAL && alloc_calls == 0,
	    "a GiB past the table is EINVAL and allocates nothing");
	error = l2_get(100000);
	check(error == EINVAL, "a far GiB is EINVAL");

	/* The allocation fails: ENOMEM, no table, first-level entry unset. */
	alloc_fails = 1;
	error = l2_get(5);
	check(error == ENOMEM, "a failed allocation is ENOMEM");
	check(sc.l2[5] == NULL && sc.l1[5] == 0,
	    "a failed allocation leaves no table and no entry");

	/* It fails again: still an error, not a stale table. */
	error = l2_get(5);
	check(error == ENOMEM, "a second failure is still ENOMEM");

	/* The last valid GiB fails the same way. */
	error = l2_get(511);
	check(error == ENOMEM && sc.l2[511] == NULL,
	    "the last GiB fails cleanly too");

	/* The allocator recovers: the table is made and the entry set. */
	alloc_fails = 0;
	error = l2_get(5);
	check(error == 0 && sc.l2[5] != NULL && (sc.l1[5] & 0x3) == 0x3,
	    "after a failure the table is made and the entry is set");

	/* A table that exists is reused, not allocated again. */
	alloc_calls = 0;
	error = l2_get(5);
	check(error == 0 && alloc_calls == 0, "an existing table is reused");

	free(sc.l2[5]);
	if (failures != 0) {
		printf("failed: %d of %d\n", failures, checks);
		return (1);
	}
	printf("passed: %d\n", checks);
	return (0);
}
