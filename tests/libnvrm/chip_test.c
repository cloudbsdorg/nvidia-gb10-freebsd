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
#include <class/clc761.h>

#include "nvrm_internal.h"
#include "t.h"
#include "chip_fixture.h"
#include "fault_calloc.h"

/* The most pairs the tests read (two numbers each). */
#define MAX_PAIRS	512

/* a device list holding only the usermode class of a made-up chip */
static const uint32_t fx_modes[] = { FX_CLS_USERMODE };
static const uint32_t fx2_modes[] = { FX2_CLS_USERMODE };

/* The usermode classes the GA106M card listed on the boot of 2026-12-29 (with
 * its GPFIFO class), without the Hopper and Blackwell ones. */
static const uint32_t ga106_classes[] = { 0x80, 0x2080, 0xc56f, 0xc361, 0xc461,
    0xc561 };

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
	const uint32_t list[] = { FX_CLS_COMPUTE };
	const uint64_t key[] = { FX_CLS_GPFIFO, FX_CLS_COMPUTE };

	capture_builtin();
	CHECK(nvrm_family_match(nvrm_family_rows(&n), n, key, 2) == NULL);
	CHECK_EQ(nvrm_compute_capability_for(FX_ARCH, FX_IMPL_PLAIN, &major,
	    &minor), 0);
	CHECK(nvrm_chipset_name_for(FX_ARCH, FX_IMPL_PLAIN) == NULL);
	CHECK_EQ(nvrm_chip_chan_class(NVRM_RM_CLS_COMPUTE, list, 1), 0);
	CHECK_EQ(nvrm_chip_usermode_class(fx_modes, 1), 0);
	CHECK(nvrm_cs_class_find(FX_CLS_COMPUTE) == NULL);
	CHECK(nvrm_cs_class_highest() < FX_CLS_COMPUTE);
}

static void
test_registered(void)
{
	const nvrm_family *rows;
	const uint64_t key[] = { FX_CLS_GPFIFO, FX_CLS_COMPUTE };
	const uint32_t compute_only[] = { FX_CLS_COMPUTE };
	const uint32_t other[] = { FX_CLS_3D };
	uint64_t pairs[MAX_PAIRS];
	uint32_t major = 0, minor = 0;
	unsigned n, chips, i;
	char list[64];

	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	(void)nvrm_chip_list(&chips);
	CHECK_EQ(chips, built_in_chips + 1);
	/* the family: the first row, found by its key pair */
	rows = nvrm_family_rows(&n);
	CHECK_EQ(n, built_in_rows + 1);
	CHECK(nvrm_family_match(rows, n, key, 2) == &rows[0]);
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
	/* the channel classes: the first the device lists */
	CHECK_EQ(nvrm_chip_chan_class(NVRM_RM_CLS_COMPUTE, compute_only, 1),
	    FX_CLS_COMPUTE);
	CHECK_EQ(nvrm_chip_chan_class(NVRM_RM_CLS_COMPUTE, other, 1), 0);
	CHECK_EQ(nvrm_chip_chan_class(NVRM_RM_CLS_3D, compute_only, 1), 0);
	CHECK_EQ(nvrm_chip_usermode_class(fx_modes, 1), FX_CLS_USERMODE);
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

/* The newest chip is asked first: a made-up chip registered after another wins for a
 * device that lists the classes of both; an empty chipset group does not hide the
 * names of the chip before it; a count that no array holds is refused. */
static void
test_order_and_shadow(void)
{
	const uint32_t both[] = { FX_CLS_COMPUTE, FX2_CLS_COMPUTE };
	const uint32_t first_only[] = { FX_CLS_COMPUTE };
	unsigned rows, n;

	nvrm_chip_unregister_all();
	CHECK_EQ(nvrm_chip_register(&fixture_chip), 0);
	CHECK_EQ(nvrm_chip_chan_class(NVRM_RM_CLS_COMPUTE, both, 2), FX_CLS_COMPUTE);
	CHECK_EQ(nvrm_chip_usermode_class(fx_modes, 1), FX_CLS_USERMODE);
	CHECK_EQ(nvrm_chip_register(&fixture_chip_second), 0);
	CHECK_EQ(nvrm_chip_chan_class(NVRM_RM_CLS_COMPUTE, both, 2), FX2_CLS_COMPUTE);
	CHECK_EQ(nvrm_chip_chan_class(NVRM_RM_CLS_COMPUTE, first_only, 1), FX_CLS_COMPUTE);
	CHECK_EQ(nvrm_chip_usermode_class(fx2_modes, 1), FX2_CLS_USERMODE);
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
	const uint64_t key[] = { FX_CLS_GPFIFO, FX_CLS_COMPUTE };
	unsigned n, chips, i;

	nvrm_chip_unregister_all();
	(void)nvrm_chip_list(&chips);
	CHECK_EQ(chips, built_in_chips);
	check_builtin_after(0);
	CHECK(nvrm_family_match(nvrm_family_rows(&n), n, key, 2) == NULL);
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

/* Every built-in family names a usermode class, and the one asked for on a card is in the list the card gave: on the
 * GA106M the class is AMPERE_USERMODE_A (0xc561), never one of a newer family that the card does not list (the first
 * boot of this card asked for the class of the first chip of the library, which this card does not list: RM status 0x56,
 * not supported).  The classes from HOPPER_USERMODE_A on take parameters; the older ones take none (RM usermode_api.c). */
static void
test_usermode_per_family(void)
{
	const nvrm_chip *const *list;
	unsigned c, n;
	const uint32_t blackwell_only[] = { 0x80, 0xc761 };
	const uint32_t none[] = { 0x80, 0x2080 };

	nvrm_chip_unregister_all();
	list = nvrm_chip_list(&n);
	CHECK(n > 0);
	for (c = 0; c < n; c++) {
		CHECK(list[c]->usermode_class != 0);
		if (list[c]->usermode_class == 0)
			printf("chip %s has no usermode class\n", list[c]->dir);
	}
	CHECK_EQ(nvrm_chip_usermode_class(ga106_classes, sizeof(ga106_classes) / sizeof(ga106_classes[0])),
	    AMPERE_USERMODE_A);
	CHECK_EQ(nvrm_chip_usermode_class(blackwell_only, 2), BLACKWELL_USERMODE_A);
	CHECK_EQ(nvrm_chip_usermode_class(none, 2), 0);
	CHECK_EQ(nvrm_chip_usermode_class(NULL, 0), 0);
}

int
main(void)
{
	test_before();
	test_usermode_per_family();
	test_registered();
	test_refused();
	test_order_and_shadow();
	test_unregister();
	return (t_done("chip_test"));
}
