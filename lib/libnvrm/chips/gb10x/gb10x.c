/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10x.c - the GB10x chip family: its family rows, compute capabilities and
 * chipset names (see nvrm_chip.h).  Every class is named by the class header
 * of open-gpu-kernel-modules, every architecture and implementation by
 * ctrl2080mc.h.
 */
#include "../nvrm_chip_ids.h"

#include <class/cl902d.h>
#include <class/clc661.h>
#include <class/clc96f.h>
#include <class/clc761.h>
#include <class/clc9b5.h>
#include <class/clcd40.h>
#include <class/clcd97.h>
#include <class/clcdb0.h>
#include <class/clcdc0.h>

static const nvrm_family gb10x_families[] = {
	{
		.name = "GB10x",
		.cls_gpfifo = BLACKWELL_CHANNEL_GPFIFO_A,
		.cls_compute = BLACKWELL_COMPUTE_A,
		.cls_eng3d = BLACKWELL_A,
		.cls_copy = BLACKWELL_DMA_COPY_A,
		.cls_eng2d = FERMI_TWOD_A,
		.cls_m2mf = BLACKWELL_INLINE_TO_MEMORY_A,
		.cls_vdec = NVCDB0_VIDEO_DECODER,
		SM_LIMITS_227K,
		.page_sizes = PAGE_SIZES_TO_512M,
	},
};

static const nvrm_compute_row gb10x_compute[] = {
	COMPUTE(GB100, GB100, 10, 0),	/* literal: compute capability */
	COMPUTE(GB100, GB102, 10, 0),	/* literal: compute capability */
};

static const nvrm_chipset_chip gb10x_chipset[] = {
	CHIPSET(GB100),
	CHIPSET(GB102),
	CHIPSET(GB110),
	CHIPSET(GB112),
};

NVRM_CHIP_DEFINE(gb10x, GB100,
	.chan_class = {
		[NVRM_RM_CLS_COMPUTE] = BLACKWELL_COMPUTE_A,
		[NVRM_RM_CLS_GPFIFO] = BLACKWELL_CHANNEL_GPFIFO_A,
	},
	.usermode_class = HOPPER_USERMODE_A,
	.cs = &nvrm_cs_qmd5,
);
