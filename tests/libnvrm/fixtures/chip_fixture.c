/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chip_fixture.c - the made-up chips of chip_test.c (chip_fixture.h): one a
 * real chip would look like, one that repeats its architecture, one with as
 * many family rows as the registry holds.
 */
#include <sys/param.h>

#include <limits.h>

#include "chip_fixture.h"

static const nvrm_family fx_families[] = {
	{
		.name = FX_FAMILY_NAME,
		.cls_gpfifo = FX_CLS_GPFIFO,
		.cls_compute = FX_CLS_COMPUTE,
		.cls_eng3d = FX_CLS_3D,
		.cls_copy = FX_CLS_COPY,
	},
};

static const nvrm_compute_row fx_compute[] = {
	{ .architecture = FX_ARCH, .implementation = FX_IMPL_PLAIN,
	  .major = FX_COMPUTE_MAJOR, .minor = FX_COMPUTE_MINOR },
};

static const nvrm_chipset_chip fx_chipset[] = {
	{ .implementation = FX_IMPL_PLAIN, .name = "FX100" },
	{ .implementation = FX_IMPL_WIDE, .name = "FX102" },
};

/* The launch row of the made-up compute class: it only has to be found. */
static const uint32_t fx_cs_classes[] = { FX_CLS_COMPUTE };

static const nvrm_cs_class fx_cs = {
	.name = "made-up QMD",
	.classes = fx_cs_classes,
	.nclasses = nitems(fx_cs_classes),
};

const nvrm_chip fixture_chip = {
	.dir = "fixture",
	.families = fx_families,
	.nfamilies = nitems(fx_families),
	.compute = fx_compute,
	.ncompute = nitems(fx_compute),
	.chipset = {
		.architecture = FX_ARCH,
		.chips = fx_chipset,
		.count = nitems(fx_chipset),
	},
	.chan_class = {
		[NVRM_RM_CLS_COMPUTE] = FX_CLS_COMPUTE,
		[NVRM_RM_CLS_GPFIFO] = FX_CLS_GPFIFO,
	},
	.usermode_class = FX_CLS_USERMODE,
	.cs = &fx_cs,
};

const nvrm_chip fixture_chip_same_arch = {
	.dir = "fixture-same-arch",
	.chipset = {
		.architecture = FX_ARCH,
		.chips = fx_chipset,
		.count = nitems(fx_chipset),
	},
};

/* A chip with no rows at all: it can be registered over and over. */
const nvrm_chip fixture_chip_empty = {
	.dir = "fixture-empty",
};

static const nvrm_family fx_many[FX_MANY_ROWS] = {
	[0] = { .name = "FXMANY", .cls_gpfifo = FX_CLS_GPFIFO,
	    .cls_compute = FX_CLS_COMPUTE },
};

const nvrm_chip fixture_chip_many_rows = {
	.dir = "fixture-many-rows",
	.families = fx_many,
	.nfamilies = nitems(fx_many),
};

const nvrm_chip fixture_chip_second = {
	.dir = "fixture-second",
	.chan_class = {
		[NVRM_RM_CLS_COMPUTE] = FX2_CLS_COMPUTE,
	},
	.usermode_class = FX2_CLS_USERMODE,
};

/* The group is empty (count 0): it names an architecture and no chip. */
const nvrm_chip fixture_chip_empty_group = {
	.dir = "fixture-empty-group",
	.chipset = {
		.architecture = FX_ARCH,
	},
};

const nvrm_chip fixture_chip_huge_count = {
	.dir = "fixture-huge-count",
	.families = fx_many,
	.nfamilies = UINT_MAX,
};
