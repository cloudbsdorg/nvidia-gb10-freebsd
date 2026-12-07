/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gb10smmu_unwind_test.c - the unwind of the gb10smmu module's load path.
 *
 * The load path takes things in steps: the memory regions the IORT gives,
 * the level-2 table's index, the SMMU's register window, the stream table
 * and the queues.  When a step fails, everything taken so far is given
 * back.  That is one ladder with one function: the load path names the
 * rung it reached and the unwind gives back everything up to it, in one
 * order.  Three helpers that differ only in which of the four they call
 * are the shape that goes wrong: a new step is added to one of them and
 * not to the others.
 *
 * The code under test is the module's own gb10smmu_unwind(): the shell
 * test takes it, and the rungs it names, out of
 * driver/platform/nvidia/gb10/smmu/gb10smmu_*.c into gb10smmu_unwind_case.inc beside this
 * file, so this test runs the code the module builds and not a copy of it.
 */
#include <stdio.h>
#include <string.h>

/* The fakes: each one says that it was called. */
static char calls[128];
static int ncalls;

static void
record(const char *what)
{
	size_t len = strlen(what);

	if (ncalls > 0 && strlen(calls) + len + 2 < sizeof(calls))
		strcat(calls, " ");
	if (strlen(calls) + len + 1 < sizeof(calls))
		strcat(calls, what);
	ncalls++;
}

static void
free_tables(void)
{
	record("tables");
}

static void
gb10smmu_unmap_regs(void)
{
	record("regs");
}

static void
gb10smmu_free_l2(void)
{
	record("l2");
}

static void
free_rmrs(void)
{
	record("rmrs");
}

/* The module's own gb10smmu_unwind() and the rungs it names. */
#include "gb10smmu_unwind_case.inc"

static int failures;

static void
check(int ok, const char *what)
{
	if (ok) {
		printf("ok   %s\n", what);
		return;
	}
	failures++;
	printf("FAIL %s\n", what);
}

static void
reset(void)
{
	calls[0] = '\0';
	ncalls = 0;
}

/*
 * rung_gives NAME RUNG EXPECTED: the unwind at RUNG gives back exactly
 * EXPECTED, in that order.
 */
static void
rung_gives(const char *name, int rung, const char *expected)
{
	char what[160];

	reset();
	gb10smmu_unwind(rung);
	snprintf(what, sizeof(what), "%s: the unwind gives back %s", name,
	    expected);
	check(strcmp(calls, expected) == 0, what);
}

int
main(void)
{
	/* The facts are in, nothing else: the memory regions and no more. */
	rung_gives("the facts", UNWIND_FACTS, "rmrs");

	/* The level-2 index is there, the tables are not. */
	rung_gives("the level-2 index", UNWIND_L2, "l2 rmrs");

	/* The register window is mapped, the tables are not. */
	rung_gives("the register window", UNWIND_REGS, "regs l2 rmrs");

	/* Everything is there: give it all back, in the order it was taken. */
	rung_gives("the tables", UNWIND_TABLES, "tables regs l2 rmrs");

	if (failures != 0) {
		printf("failed: %d\n", failures);
		return (1);
	}
	printf("passed: 4\n");
	return (0);
}
