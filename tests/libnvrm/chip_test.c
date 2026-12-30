/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chip_test.c - the chip registry (nvrm_chip.h) with made-up chips
 * (fixtures/chip_fixture.[ch]): a chip registers through the same call the
 * built-in ones are listed by, every lookup finds its rows next to the real
 * ones, and nothing of the real chips changes.  The made-up chip names no real
 * class, architecture or chip, and is matched independently of the real rows:
 * the real rows are only compared with themselves, before and after.
 * Built with the library sources; run: chip_test.
 */
#include <sys/param.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <class/clc561.h>
#include <class/clc661.h>
#include <class/clc761.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>

#include "nvrm_internal.h"
#include "t.h"
#include "chip_fixture.h"
#include "fault_calloc.h"

/* The most pairs the tests read (two numbers each). */
#define MAX_PAIRS	512

/* The classes the made-up chips require of a device. */
static const uint32_t fx_all[] = { FX_CLS_GPFIFO, FX_CLS_COMPUTE, FX_CLS_COPY,
    FX_CLS_USERMODE };
static const uint32_t fx_no_copy[] = { FX_CLS_GPFIFO, FX_CLS_COMPUTE,
    FX_CLS_USERMODE };
static const uint32_t fx2_all[] = { FX2_CLS_GPFIFO, FX2_CLS_COMPUTE,
    FX2_CLS_COPY, FX2_CLS_USERMODE };


static unsigned built_in_chips;
static unsigned built_in_rows;
static nvrm_family built_in[NVRM_CHIP_FAMILIES_MAX];
static uint64_t built_in_compute[MAX_PAIRS], built_in_chipset[MAX_PAIRS];
static unsigned n_compute, n_chipset;

static void
capture_builtin(void)
{
	const nvrm_family *rows;

	(void)nvrm_chip_list(&built_in_chips);
	rows = nvrm_family_rows(&built_in_rows);
	CHECK(built_in_rows > 0 && built_in_rows <= NVRM_CHIP_FAMILIES_MAX);
	memcpy(built_in, rows, built_in_rows * sizeof(built_in[0]));
	n_compute = nvrm_compute_pairs(built_in_compute, MAX_PAIRS);
	n_chipset = nvrm_chipset_pairs(built_in_chipset, MAX_PAIRS);
}

/* The real rows are where they were, after the made-up ones. */
static void
check_builtin_after(unsigned extra_rows)
{
	const nvrm_family *rows;
	unsigned n, i;

	rows = nvrm_family_rows(&n);
	CHECK_EQ(n, built_in_rows + extra_rows);
	for (i = 0; i < built_in_rows; i++)
		CHECK(memcmp(&rows[extra_rows + i], &built_in[i],
		    sizeof(built_in[i])) == 0);
}

static void
test_before(void)
{
	uint32_t major, minor;
	unsigned n;
	char err[160];
	nvrm_family row;

	capture_builtin();
	fixture_chip_many_rows_build();
	CHECK(nvrm_family_match(nvrm_family_rows(&n), n, FX_ARCH,
	    FX_IMPL_PLAIN) == NULL);
	CHECK(nvrm_chip_find(FX_ARCH, FX_IMPL_PLAIN) == NULL);
	CHECK_EQ(nvrm_chip_resolve(FX_ARCH, FX_IMPL_PLAIN, fx_all, 4, &row, err,
	    sizeof(err)), NVRM_E_NOTSUP);
	CHECK(strstr(err, "no chip of this library names") != NULL);
	CHECK_EQ(nvrm_compute_capability_for(FX_ARCH, FX_IMPL_PLAIN, &major,
	    &minor), 0);
	CHECK(nvrm_chipset_name_for(FX_ARCH, FX_IMPL_PLAIN) == NULL);
	CHECK(nvrm_cs_class_find(FX_CLS_COMPUTE) == NULL);
	CHECK(nvrm_cs_class_highest() < FX_CLS_COMPUTE);
}

static void
test_registered(void)
{
	const nvrm_family *rows;
	const uint32_t no_usermode[] = { FX_CLS_GPFIFO, FX_CLS_COMPUTE,
	    FX_CLS_COPY };
	const uint32_t other[] = { FX_CLS_3D };
	nvrm_family row;
	char err[200];
	uint64_t pairs[MAX_PAIRS];
	uint32_t major = 0, minor = 0;
	unsigned n, chips, i;
	char list[64];

	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	(void)nvrm_chip_list(&chips);
	CHECK_EQ(chips, built_in_chips + 1);
	/* the family: the first row, found by the architecture of the chip */
	rows = nvrm_family_rows(&n);
	CHECK_EQ(n, built_in_rows + 1);
	CHECK(nvrm_family_match(rows, n, FX_ARCH, FX_IMPL_PLAIN) == &rows[0]);
	CHECK(nvrm_family_match(rows, n, FX_ARCH, FX_IMPL_WIDE) == &rows[0]);
	CHECK(nvrm_chip_find(FX_ARCH, FX_IMPL_PLAIN) == &rows[0]);
	CHECK_STR(rows[0].name, FX_FAMILY_NAME);
	check_builtin_after(1);
	/* the compute capability and the chipset names, next to the real ones */
	CHECK_EQ(nvrm_compute_capability_for(FX_ARCH, FX_IMPL_PLAIN, &major,
	    &minor), 1);
	CHECK_EQ(major, FX_COMPUTE_MAJOR);
	CHECK_EQ(minor, FX_COMPUTE_MINOR);
	CHECK_EQ(nvrm_compute_capability_for(FX_ARCH, FX_IMPL_WIDE, &major,
	    &minor), 0);
	CHECK_STR(nvrm_chipset_name_for(FX_ARCH, FX_IMPL_PLAIN), "FX100");
	CHECK_STR(nvrm_chipset_name_for(FX_ARCH, FX_IMPL_WIDE), "FX102");
	CHECK(nvrm_chipset_name_for(FX_ARCH, FX_IMPL_WIDE + 1) == NULL);
	n = nvrm_compute_pairs(pairs, MAX_PAIRS);
	CHECK_EQ(n, n_compute + 2);
	for (i = 0; i < n_compute; i++)
		CHECK_EQ(pairs[i], built_in_compute[i]);
	n = nvrm_chipset_pairs(pairs, MAX_PAIRS);
	CHECK_EQ(n, n_chipset + 4);
	/* the real chipset pairs are the first ones: the made-up architecture is
	 * above the real ones, and the walk goes lowest architecture first */
	for (i = 0; i < n_chipset; i++)
		CHECK_EQ(pairs[i], built_in_chipset[i]);
	CHECK(nvrm_chipset_pairs(pairs, 1) == 0);
	/* a short output holds whole pairs only */
	CHECK_EQ(nvrm_chipset_pairs(pairs, 3), 2);
	/* the device is the row, and its classes are checked against it */
	CHECK_EQ(nvrm_chip_resolve(FX_ARCH, FX_IMPL_PLAIN, fx_all, 4, &row, err,
	    sizeof(err)), NVRM_OK);
	CHECK(memcmp(&row, &rows[0], sizeof(row)) == 0);
	CHECK_EQ(nvrm_family_slot_class(&row, NVRM_RM_CLS_COMPUTE, fx_all, 4),
	    FX_CLS_COMPUTE);
	CHECK_EQ(nvrm_family_slot_class(&row, NVRM_RM_CLS_3D, fx_all, 4), 0);
	CHECK_EQ(nvrm_chip_resolve(FX_ARCH, FX_IMPL_PLAIN, no_usermode, 3, &row,
	    err, sizeof(err)), NVRM_E_NOTSUP);
	CHECK(strstr(err, "0xf061") != NULL && strstr(err, "fixture") != NULL);
	CHECK_EQ(nvrm_chip_resolve(FX_ARCH, FX_IMPL_PLAIN, other, 1, &row, err,
	    sizeof(err)), NVRM_E_NOTSUP);
	/* the copy class is required as well */
	CHECK_EQ(nvrm_chip_resolve(FX_ARCH, FX_IMPL_PLAIN, fx_no_copy, 3, &row,
	    err, sizeof(err)), NVRM_E_NOTSUP);
	CHECK(strstr(err, "0xf0b5") != NULL);
	/* the launch row */
	CHECK(nvrm_cs_class_find(FX_CLS_COMPUTE) != NULL);
	CHECK_EQ(nvrm_cs_class_highest(), FX_CLS_COMPUTE);
	nvrm_cs_class_list(list, sizeof(list));
	CHECK(strstr(list, "0xf0c0") != NULL);
}

static void
test_refused(void)
{
	nvrm_chip orphan = fixture_chip;
	nvrm_compute_desc desc = { .code_va = NVRM_WINDOW_END };
	uint32_t qmd;
	char err[128];
	nvrm_chip no_rows = { .dir = "no-rows", .nfamilies = 1 };
	nvrm_chip no_compute = { .dir = "no-compute", .ncompute = 1 };
	nvrm_chip no_names = { .dir = "no-names" };
	unsigned chips, rows;

	orphan.nfamilies = 0;
	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&orphan), 0);
	CHECK(nvrm_cs_class_find(FX_CLS_COMPUTE) != NULL);
	CHECK_EQ(nvrm_compute_qmd_build(FX_CLS_COMPUTE, &desc, &qmd,
	    sizeof(qmd), err, sizeof(err)), NVRM_E_NOTSUP);
	/* the made-up chip is the only one registered */
	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	no_names.chipset.count = 1;
	(void)nvrm_chip_list(&chips);
	(void)nvrm_family_rows(&rows);
	CHECK_EQ(nvrm_chip_register(NULL), -1);
	CHECK_EQ(nvrm_chip_register(&no_rows), -1);
	CHECK_EQ(nvrm_chip_register(&no_compute), -1);
	CHECK_EQ(nvrm_chip_register(&no_names), -1);
	/* a second group of chipset names for the same architecture */
	CHECK_EQ(nvrm_chip_register(&fixture_chip_same_arch), -1);
	/* more family rows than the registry holds */
	CHECK_EQ(nvrm_chip_register(&fixture_chip_many_rows), -1);
	{
		unsigned c2, r2;

		(void)nvrm_chip_list(&c2);
		(void)nvrm_family_rows(&r2);
		CHECK_EQ(c2, chips);
		CHECK_EQ(r2, rows);
	}
	check_builtin_after(1);
}

/* The device is one row, whatever the order of the registry: two made-up
 * chips registered in either order give a device its own chip's classes, a list
 * that holds the classes of both gives no mixed set, and a list that holds the
 * classes of the other chip only is refused; an empty chipset group does not
 * hide the names of the chip before it; a count that no array holds is
 * refused. */
static void
check_each_its_own(void)
{
	nvrm_family row;
	uint32_t both[8];
	char err[200];

	memcpy(both, fx_all, sizeof(fx_all));
	memcpy(both + 4, fx2_all, sizeof(fx2_all));
	CHECK_EQ(nvrm_chip_resolve(FX_ARCH, FX_IMPL_PLAIN, both, 8, &row, err,
	    sizeof(err)), NVRM_OK);
	CHECK_EQ(row.cls_compute, FX_CLS_COMPUTE);
	CHECK_EQ(row.cls_usermode, FX_CLS_USERMODE);
	CHECK_EQ(nvrm_chip_resolve(FX2_ARCH, FX_IMPL_PLAIN, both, 8, &row, err,
	    sizeof(err)), NVRM_OK);
	CHECK_EQ(row.cls_compute, FX2_CLS_COMPUTE);
	CHECK_EQ(row.cls_usermode, FX2_CLS_USERMODE);
	/* the classes of the other chip only: refused, never a mixed set */
	CHECK_EQ(nvrm_chip_resolve(FX_ARCH, FX_IMPL_PLAIN, fx2_all, 4, &row,
	    err, sizeof(err)), NVRM_E_NOTSUP);
	/* the compute class of the first with the usermode class of the
	 * second: the usermode class the first requires is missing */
	both[3] = FX2_CLS_USERMODE;
	CHECK_EQ(nvrm_chip_resolve(FX_ARCH, FX_IMPL_PLAIN, both, 4, &row, err,
	    sizeof(err)), NVRM_E_NOTSUP);
}

/* A row that names no GPFIFO, compute, copy or usermode class is refused, not
 * resolved with class 0. */
static void
test_row_without_a_required_class(void)
{
	static const nvrm_compute_row cap = { .architecture = 0xf30,
	    .implementation = UINT64_MAX, .major = 1 };
	static const nvrm_family no_gpfifo = { .name = "NOGP",
	    .cls_compute = 0x20, .cls_copy = 0x30, .cls_usermode = 0x40 };
	static const nvrm_family no_usermode = { .name = "NOUM",
	    .cls_gpfifo = 0x10, .cls_compute = 0x20, .cls_copy = 0x30 };
	const uint32_t all[] = { 0x10, 0x20, 0x30, 0x40 };
	nvrm_family row;
	nvrm_chip chip = { .dir = "norequired", .families = &no_gpfifo,
	    .nfamilies = 1, .compute = &cap, .ncompute = 1 };
	char err[200];

	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&chip), 0);
	CHECK_EQ(nvrm_chip_resolve(0xf30, 0, all, 4, &row, err, sizeof(err)),
	    NVRM_E_NOTSUP);
	CHECK(strstr(err, "NOGP") != NULL);
	nvrm_chip_unregister_all();
	chip.families = &no_usermode;
	CHECK_EQ(nvrm_chip_register(&chip), 0);
	CHECK_EQ(nvrm_chip_resolve(0xf30, 0, all, 4, &row, err, sizeof(err)),
	    NVRM_E_NOTSUP);
	CHECK(strstr(err, "NOUM") != NULL);
	nvrm_chip_unregister_all();
}

/* Each class a row requires, GPFIFO, compute, copy and usermode: a device that
 * does not list it is refused naming the class and its kind, and a row that
 * does not name it is refused naming its kind. */
static void
test_each_required_slot(void)
{
	static const char *const labels[] = { "GPFIFO", "compute", "copy",
	    "usermode" };
	static const nvrm_compute_row cap = { .architecture = 0xf50,
	    .implementation = UINT64_MAX, .major = 1 };
	const uint32_t all[] = { 0x10, 0x20, 0x30, 0x40 };
	nvrm_family fam;
	nvrm_chip chip = { .dir = "slots", .families = &fam, .nfamilies = 1,
	    .compute = &cap, .ncompute = 1 };
	uint32_t list[4];
	nvrm_family row;
	unsigned i, k, n;
	char err[200], want[32];

	for (i = 0; i < 4; i++) {
		/* the device lacks class i */
		fam = (nvrm_family){ .name = "SLOTS", .cls_gpfifo = 0x10,
		    .cls_compute = 0x20, .cls_copy = 0x30,
		    .cls_usermode = 0x40 };
		for (k = 0, n = 0; k < 4; k++)
			if (k != i)
				list[n++] = all[k];
		nvrm_chip_unregister_all();
		CHECK_EQ(nvrm_chip_register(&chip), 0);
		CHECK_EQ(nvrm_chip_resolve(0xf50, 0, list, 3, &row, err,
		    sizeof(err)), NVRM_E_NOTSUP);
		snprintf(want, sizeof(want), "class 0x%04x, the %s", all[i],
		    labels[i]);
		CHECK(strstr(err, want) != NULL);
		/* the row does not name class i */
		fam = (nvrm_family){ .name = "SLOTS",
		    .cls_gpfifo = i == 0 ? 0 : 0x10,
		    .cls_compute = i == 1 ? 0 : 0x20,
		    .cls_copy = i == 2 ? 0 : 0x30,
		    .cls_usermode = i == 3 ? 0 : 0x40 };
		nvrm_chip_unregister_all();
		CHECK_EQ(nvrm_chip_register(&chip), 0);
		CHECK_EQ(nvrm_chip_resolve(0xf50, 0, all, 4, &row, err,
		    sizeof(err)), NVRM_E_NOTSUP);
		snprintf(want, sizeof(want), "names no %s class", labels[i]);
		CHECK(strstr(err, want) != NULL);
	}
	nvrm_chip_unregister_all();
}

/* A chip whose rows leave a choice, or that repeats the architecture of one
 * registered, is refused whatever the order; architecture zero is no
 * architecture. */
static void
test_ambiguity_refused(void)
{
	static const uint64_t five_six[] = { 5, 6, UINT64_MAX };
	static const uint64_t six_seven[] = { 6, 7, UINT64_MAX };
	static const nvrm_compute_row cap = { .architecture = 0xf40,
	    .implementation = UINT64_MAX, .major = 1 };
	static const nvrm_compute_row cap_fx = { .architecture = FX_ARCH,
	    .implementation = UINT64_MAX, .major = 1 };
	static const nvrm_compute_row cap0 = { .architecture = 0,
	    .implementation = UINT64_MAX, .major = 1 };
	static const nvrm_family two_defaults[] = { { .name = "A" },
	    { .name = "B" } };
	static const nvrm_family overlap[] = {
		{ .name = "A", .impls = five_six },
		{ .name = "B", .impls = six_seven } };
	static const nvrm_family no_arch[] = { { .name = "ZERO",
	    .cls_gpfifo = 1, .cls_compute = 2, .cls_copy = 3,
	    .cls_usermode = 4 } };
	const uint32_t all[] = { 1, 2, 3, 4 };
	nvrm_chip defaults = { .dir = "two-defaults", .families = two_defaults,
	    .nfamilies = 2, .compute = &cap, .ncompute = 1 };
	nvrm_chip overlapping = { .dir = "overlap", .families = overlap,
	    .nfamilies = 2, .compute = &cap, .ncompute = 1 };
	nvrm_chip again = { .dir = "same-as-first", .compute = &cap_fx,
	    .ncompute = 1 };
	nvrm_chip zero = { .dir = "zero", .families = no_arch, .nfamilies = 1,
	    .compute = &cap0, .ncompute = 1 };
	nvrm_family row;
	char err[200];

	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&defaults), -1);
	CHECK_EQ(nvrm_chip_register(&overlapping), -1);
	/* a second chip of an architecture a chip already is */
	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	CHECK_EQ(nvrm_chip_register(&again), -1);
	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&again), 0);
	CHECK_EQ(nvrm_chip_register(&fixture_chip), -1);
	nvrm_chip_unregister_all();
	/* architecture zero is not matched */
	CHECK_EQ(nvrm_chip_register(&zero), 0);
	CHECK(nvrm_chip_find(0, 0) == NULL);
	CHECK_EQ(nvrm_chip_resolve(0, 0, all, 4, &row, err, sizeof(err)),
	    NVRM_E_NOTSUP);
	nvrm_chip_unregister_all();
}

static void
test_order_and_shadow(void)
{
	unsigned rows, n;

	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	CHECK_EQ(nvrm_chip_register(&fixture_chip_second), 0);
	/* the newest chip is listed first */
	CHECK(nvrm_chip_list(&n)[0] == &fixture_chip_second);
	check_each_its_own();
	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&fixture_chip_second), 0);
	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	check_each_its_own();
	/* an empty chipset group of the same architecture, registered last */
	CHECK_EQ(nvrm_chip_register(&fixture_chip_empty_group), 0);
	CHECK_STR(nvrm_chipset_name_for(FX_ARCH, FX_IMPL_PLAIN), "FX100");
	/* a count no array holds: refused whatever the arithmetic */
	(void)nvrm_family_rows(&rows);
	CHECK_EQ(nvrm_chip_register(&fixture_chip_huge_count), -1);
	(void)nvrm_family_rows(&n);
	CHECK_EQ(n, rows);
	nvrm_chip_unregister_all();
}

static void
test_unregister(void)
{
	unsigned n, chips, i;

	nvrm_chip_unregister_all();
	(void)nvrm_chip_list(&chips);
	CHECK_EQ(chips, built_in_chips);
	check_builtin_after(0);
	CHECK(nvrm_family_match(nvrm_family_rows(&n), n, FX_ARCH,
	    FX_IMPL_PLAIN) == NULL);
	CHECK(nvrm_chipset_name_for(FX_ARCH, FX_IMPL_PLAIN) == NULL);
	CHECK(nvrm_cs_class_find(FX_CLS_COMPUTE) == NULL);
	/* the architecture is free again, and the registry fills up to its bound */
	CHECK_EQ(nvrm_chip_register(&fixture_chip_same_arch), 0);
	nvrm_chip_unregister_all();
	for (i = built_in_chips; i < NVRM_CHIP_MAX; i++)
		CHECK_EQ(nvrm_chip_register(&fixture_chip_empty), 0);
	CHECK_EQ(nvrm_chip_register(&fixture_chip_empty), -1);
	(void)nvrm_chip_list(&chips);
	CHECK_EQ(chips, NVRM_CHIP_MAX);
	check_builtin_after(0);
	nvrm_chip_unregister_all();
}

/* The classes a row requires, as a device of it lists them. */
static unsigned
row_classes(const nvrm_family *r, uint32_t *out)
{
	out[0] = r->cls_gpfifo;
	out[1] = r->cls_compute;
	out[2] = r->cls_copy;
	out[3] = r->cls_usermode;
	return (4);
}

/* An implementation the row serves: the one it names, else one that no
 * row names (0x7e). */
static uint64_t
row_impl(const nvrm_family *r)
{
	return (r->impls != NULL ? r->impls[0] : 0x7e);
}

/* Every built-in row names a usermode class and the GPFIFO, compute and
 * copy classes; a device of it, listing the classes of any other row as well,
 * resolves to that row and gets its own classes in each slot, whatever the
 * order of the registry; a list of two generations never gives a mixed set. */
static void
test_each_row_is_itself(void)
{
	const nvrm_family *rows;
	nvrm_family got;
	uint32_t mine[4], theirs[4], both[8], mixed[4];
	unsigned n, a, b;
	char err[256];

	nvrm_chip_unregister_all();
	rows = nvrm_family_rows(&n);
	CHECK(n > 0);
	for (a = 0; a < n; a++) {
		CHECK(rows[a].cls_usermode != 0 && rows[a].cls_gpfifo != 0 &&
		    rows[a].cls_compute != 0 && rows[a].cls_copy != 0);
		row_classes(&rows[a], mine);
		CHECK_EQ(nvrm_chip_resolve(rows[a].architecture, row_impl(&rows[a]),
		    mine, 4, &got, err, sizeof(err)), NVRM_OK);
		CHECK(memcmp(&got, &rows[a], sizeof(got)) == 0);
		for (b = 0; b < n; b++) {
			if (b == a)
				continue;
			row_classes(&rows[b], theirs);
			memcpy(both, mine, sizeof(mine));
			memcpy(both + 4, theirs, sizeof(theirs));
			if (rows[a].chip != rows[b].chip)
				CHECK_EQ(nvrm_chip_resolve(rows[a].architecture,
				    row_impl(&rows[a]), both, 8, &got, err,
				    sizeof(err)), NVRM_OK);
			else
				continue;
			CHECK(memcmp(&got, &rows[a], sizeof(got)) == 0);
			/* the GPFIFO class of this row with the rest of the
			 * other: the compute class this row requires is gone */
			mixed[0] = mine[0];
			memcpy(mixed + 1, theirs + 1, 3 * sizeof(theirs[0]));
			if (mixed[1] != mine[1])
				CHECK_EQ(nvrm_chip_resolve(rows[a].architecture,
				    row_impl(&rows[a]), mixed, 4, &got, err,
				    sizeof(err)), NVRM_E_NOTSUP);
		}
	}
}

/* A device that lists the usermode classes of Hopper and Blackwell, with all
 * the classes of both, is a GB100 or a GB200 by its architecture and gets its
 * own, with the registry as it is and with made-up chips registered before
 * or after. */
static void
check_hopper_blackwell(void)
{
	const nvrm_family *found100, *found200;
	nvrm_family gb100, gb200;
	uint32_t both[8];
	char err[256];

	found100 = nvrm_chip_find(NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GB100, 0);
	found200 = nvrm_chip_find(NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GB200, 0);
	CHECK(found100 != NULL && found200 != NULL);
	row_classes(found100, both);
	row_classes(found200, both + 4);
	CHECK_EQ(nvrm_chip_resolve(NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GB100,
	    0, both, 8, &gb100, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(gb100.cls_usermode, HOPPER_USERMODE_A);
	CHECK_EQ(nvrm_chip_resolve(NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GB200,
	    0, both, 8, &gb200, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(gb200.cls_usermode, BLACKWELL_USERMODE_A);
}

static void
test_hopper_and_blackwell_usermode(void)
{
	nvrm_chip_unregister_all();
	check_hopper_blackwell();
	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	CHECK_EQ(nvrm_chip_register(&fixture_chip_second), 0);
	check_hopper_blackwell();
	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&fixture_chip_second), 0);
	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	check_hopper_blackwell();
	nvrm_chip_unregister_all();
}

/* GA100 is the A family, every other implementation of the architecture the
 * B family, each with its own channel classes; an implementation no row names
 * takes the default row when the classes are its; an architecture no chip
 * names is refused by name; a class the row requires and the device does not
 * list is refused naming the class and the chip. */
static void
test_ampere_families(void)
{
	const uint64_t ampere = NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GA100;
	const nvrm_family *a, *b;
	nvrm_family got;
	uint32_t ca[4], cb[4];
	char err[256];

	nvrm_chip_unregister_all();
	a = nvrm_chip_find(ampere, NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA100);
	b = nvrm_chip_find(ampere, NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA102);
	CHECK(a != NULL && b != NULL && a != b);
	CHECK(a->cls_compute != b->cls_compute && a->cls_copy != b->cls_copy);
	CHECK(nvrm_chip_find(ampere, 0x7e) == b);
	row_classes(a, ca);
	row_classes(b, cb);
	CHECK_EQ(nvrm_chip_resolve(ampere,
	    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA100, ca, 4, &got, err,
	    sizeof(err)), NVRM_OK);
	CHECK(memcmp(&got, a, sizeof(got)) == 0);
	CHECK_EQ(nvrm_chip_resolve(ampere, 0x7e, cb, 4, &got, err,
	    sizeof(err)), NVRM_OK);
	CHECK(memcmp(&got, b, sizeof(got)) == 0);
	/* the B classes on a GA100: refused, naming the missing A class */
	CHECK_EQ(nvrm_chip_resolve(ampere,
	    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA100, cb, 4, &got, err,
	    sizeof(err)), NVRM_E_NOTSUP);
	CHECK(strstr(err, "0xc6") != NULL && strstr(err, "ga10x") != NULL);
	/* the A classes on another implementation: refused */
	CHECK_EQ(nvrm_chip_resolve(ampere,
	    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA102, ca, 4, &got, err,
	    sizeof(err)), NVRM_E_NOTSUP);
	CHECK_EQ(nvrm_chip_resolve(0x1234, 0, cb, 4, &got, err, sizeof(err)),
	    NVRM_E_NOTSUP);
	CHECK(strstr(err, "0x1234") != NULL);
}

int
main(void)
{
	test_before();
	test_each_row_is_itself();
	test_hopper_and_blackwell_usermode();
	test_ampere_families();
	test_registered();
	test_refused();
	test_row_without_a_required_class();
	test_each_required_slot();
	test_ambiguity_refused();
	test_order_and_shadow();
	test_unregister();
	return (t_done("chip_test"));
}
