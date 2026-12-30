/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gh100.c - the GH100 chip family: its family rows, compute capabilities and
 * chipset names (see nvrm_chip.h).  Every class is named by the class header
 * of open-gpu-kernel-modules, every architecture and implementation by
 * ctrl2080mc.h.
 */
#include "../nvrm_chip_ids.h"

#include <class/cl902d.h>
#include <class/cla140.h>
#include <class/clc661.h>
#include <class/clc86f.h>
#include <class/clc8b5.h>
#include <class/clcb97.h>
#include <class/clcbc0.h>

static const nvrm_family gh100_families[] = {
	{
		.name = "GH100",
		.cls_gpfifo = HOPPER_CHANNEL_GPFIFO_A,
		.cls_compute = HOPPER_COMPUTE_A,
		.cls_eng3d = HOPPER_A,
		.cls_copy = HOPPER_DMA_COPY_A,
		.cls_eng2d = FERMI_TWOD_A,
		SM_LIMITS_227K,
		.page_sizes = PAGE_SIZES_TO_512M,
	},
};

static const nvrm_compute_row gh100_compute[] = {
	COMPUTE(GH100, GH100, 9, 0),	/* literal: compute capability */
	COMPUTE(GH100, GH100_SOC, 9, 0),	/* literal: compute capability */
};

static const nvrm_chipset_chip gh100_chipset[] = {
	CHIPSET(GH100),
	CHIPSET_NAMED(GH100_SOC, "GH100"),
};

NVRM_CHIP_DEFINE(gh100, GH100,
	CHAN_CLASSES(HOPPER_A, HOPPER_COMPUTE_A, KEPLER_INLINE_TO_MEMORY_B,
	    FERMI_TWOD_A, HOPPER_DMA_COPY_A, HOPPER_CHANNEL_GPFIFO_A),
	.usermode_class = HOPPER_USERMODE_A,
	.cs = &nvrm_cs_gh100,
);
