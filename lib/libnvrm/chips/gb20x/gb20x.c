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
		SM_LIMITS_99K(48, 24),
		.page_sizes = PAGE_SIZES_TO_512M,
	},
};

static const nvrm_compute_row gb20x_compute[] = {
	COMPUTE(GB200, GB202, 12, 0),	/* literal: compute capability */
	COMPUTE(GB200, GB203, 12, 0),	/* literal: compute capability */
	COMPUTE(GB200, GB205, 12, 0),	/* literal: compute capability */
	COMPUTE(GB200, GB206, 12, 0),	/* literal: compute capability */
	COMPUTE(GB200, GB207, 12, 0),	/* literal: compute capability */
	COMPUTE(GB200, GB20B, 12, 1),	/* literal: compute capability */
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
	.chan_class = {
		[NVRM_RM_CLS_3D] = BLACKWELL_B,
		[NVRM_RM_CLS_COMPUTE] = BLACKWELL_COMPUTE_B,
		[NVRM_RM_CLS_I2M] = BLACKWELL_INLINE_TO_MEMORY_A,
		[NVRM_RM_CLS_2D] = FERMI_TWOD_A,
		[NVRM_RM_CLS_COPY] = BLACKWELL_DMA_COPY_B,
		[NVRM_RM_CLS_GPFIFO] = BLACKWELL_CHANNEL_GPFIFO_B,
	},
	.usermode_class = BLACKWELL_USERMODE_A,
	.cs = &nvrm_cs_qmd5,
);
