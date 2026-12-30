/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb20x.c - the GB20x chip family: its family rows, compute capabilities and
 * chipset names (see nvrm_chip.h).  Every class is named by the class header
 * of open-gpu-kernel-modules, every architecture and implementation by
 * ctrl2080mc.h.
 */
#include "../nvrm_chip_ids.h"

#include <class/cl902d.h>
#include <class/clc761.h>
#include <class/clca6f.h>
#include <class/clcab5.h>
#include <class/clcd40.h>
#include <class/clce97.h>
#include <class/clceb0.h>
#include <class/clcec0.h>

static const nvrm_family gb20x_families[] = {
	{
		.name = "GB20x",
		.cls_gpfifo = BLACKWELL_CHANNEL_GPFIFO_B,
		.cls_compute = BLACKWELL_COMPUTE_B,
		.cls_eng3d = BLACKWELL_B,
		.cls_copy = BLACKWELL_DMA_COPY_B,
		.cls_eng2d = FERMI_TWOD_A,
		.cls_vdec = NVCEB0_VIDEO_DECODER,
		.cls_i2m = BLACKWELL_INLINE_TO_MEMORY_A,
		.cls_usermode = BLACKWELL_USERMODE_A,
		SM_LIMITS_99K(48, 24),
		.page_sizes = PAGE_SIZES_TO_512M,
	},
};

static const nvrm_compute_row gb20x_compute[] = {
	COMPUTE(GB200, GB202, 12, 0, 12_00),	/* literal: compute capability */
	COMPUTE(GB200, GB203, 12, 0, 12_00),	/* literal: compute capability */
	COMPUTE(GB200, GB205, 12, 0, 12_00),	/* literal: compute capability */
	/* 10_04, not the 12_00 of the others: the SM version the RM answered on an
	 * RTX 5060 Ti (GB206) in the test boot 20261122T095018Z, raw 2564 in
	 * tests/data/nvrm-info-boot-20261122T095018Z/nvrm-info.json; the header
	 * keeps 10_04 beside 12_00 while the 12_* codes are validated.  The
	 * other GB20x rows have the header's 12_00, not a card's answer. */
	COMPUTE_MEASURED(GB200, GB206, 12, 0, 10_04,
	    "test boot 20261122T095018Z of an RTX 5060 Ti: raw 0x0a04"),
	COMPUTE(GB200, GB207, 12, 0, 12_00),	/* literal: compute capability */
	COMPUTE(GB200, GB20B, 12, 1, 12_01),	/* literal: compute capability */
};

static const nvrm_chipset_chip gb20x_chipset[] = {
	CHIPSET(GB200),
	CHIPSET(GB202),
	CHIPSET(GB203),
	CHIPSET(GB205),
	CHIPSET(GB206),
	CHIPSET(GB207),
	CHIPSET(GB20B),
	CHIPSET(GB20C),
};

NVRM_CHIP_DEFINE(gb20x, GB200,
	.cs = &nvrm_cs_qmd5,
);
