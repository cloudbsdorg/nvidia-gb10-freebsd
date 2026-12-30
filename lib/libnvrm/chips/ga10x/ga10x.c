/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ga10x.c - the GA10x chip family: its family rows, compute capabilities and
 * chipset names (see nvrm_chip.h).  Every class is named by the class header
 * of open-gpu-kernel-modules, every architecture and implementation by
 * ctrl2080mc.h.
 */
#include "../nvrm_chip_ids.h"

#include <class/cl902d.h>
#include <class/cla140.h>
#include <class/clc561.h>
#include <class/clc56f.h>
#include <class/clc697.h>
#include <class/clc6b0.h>
#include <class/clc6b5.h>
#include <class/clc6c0.h>
#include <class/clc797.h>
#include <class/clc7b0.h>
#include <class/clc7b5.h>
#include <class/clc7c0.h>

static const nvrm_family ga10x_families[] = {
	{
		.name = "GA10x",
		.cls_gpfifo = AMPERE_CHANNEL_GPFIFO_A,
		.cls_compute = AMPERE_COMPUTE_B,
		.cls_eng3d = AMPERE_B,
		.cls_copy = AMPERE_DMA_COPY_B,
		.cls_eng2d = FERMI_TWOD_A,
		.cls_vdec = NVC7B0_VIDEO_DECODER,
		SM_LIMITS_99K(48, 16),
		.page_sizes = PAGE_SIZES_TO_2M,
	},
	{
		.name = "GA10x",
		.cls_gpfifo = AMPERE_CHANNEL_GPFIFO_A,
		.cls_compute = AMPERE_COMPUTE_A,
		.cls_eng3d = AMPERE_A,
		.cls_copy = AMPERE_DMA_COPY_A,
		.cls_eng2d = FERMI_TWOD_A,
		.cls_vdec = NVC6B0_VIDEO_DECODER,
		SM_LIMITS_163K,
		.page_sizes = PAGE_SIZES_TO_2M,
	},
};

static const nvrm_compute_row ga10x_compute[] = {
	COMPUTE(GA100, GA100, 8, 0),	/* literal: compute capability */
	COMPUTE(GA100, GA102, 8, 6),	/* literal: compute capability */
	COMPUTE(GA100, GA103, 8, 6),	/* literal: compute capability */
	COMPUTE(GA100, GA104, 8, 6),	/* literal: compute capability */
	COMPUTE(GA100, GA106, 8, 6),	/* literal: compute capability */
	COMPUTE(GA100, GA107, 8, 6),	/* literal: compute capability */
	COMPUTE(GA100, GA10B, 8, 7),	/* literal: compute capability */
};

static const nvrm_chipset_chip ga10x_chipset[] = {
	CHIPSET(GA100),
	CHIPSET(GA102),
	CHIPSET(GA103),
	CHIPSET(GA104),
	CHIPSET(GA106),
	CHIPSET(GA107),
	CHIPSET(GA10B),
};

NVRM_CHIP_DEFINE(ga10x, GA100,
	CHAN_CLASSES(AMPERE_B, AMPERE_COMPUTE_B, KEPLER_INLINE_TO_MEMORY_B,
	    FERMI_TWOD_A, AMPERE_DMA_COPY_B, AMPERE_CHANNEL_GPFIFO_A),
	.usermode_class = AMPERE_USERMODE_A,
	.cs = &nvrm_cs_ga10x,
);
