/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * tu10x.c - the TU10x chip family: its family rows, compute capabilities and
 * chipset names (see nvrm_chip.h).  Every class is named by the class header
 * of open-gpu-kernel-modules, every architecture and implementation by
 * ctrl2080mc.h.
 */
#include "../nvrm_chip_ids.h"

#include <class/cl902d.h>
#include <class/cla140.h>
#include <class/clc461.h>
#include <class/clc46f.h>
#include <class/clc597.h>
#include <class/clc5b5.h>
#include <class/clc5c0.h>

static const nvrm_family tu10x_families[] = {
	{
		.name = "TU10x",
		.cls_gpfifo = TURING_CHANNEL_GPFIFO_A,
		.cls_compute = TURING_COMPUTE_A,
		.cls_eng3d = TURING_A,
		.cls_copy = TURING_DMA_COPY_A,
		.cls_eng2d = FERMI_TWOD_A,
		SM_LIMITS_64K,
		.page_sizes = PAGE_SIZES_TO_2M,
	},
};

static const nvrm_compute_row tu10x_compute[] = {
	COMPUTE_ALL(TU100, 7, 5),	/* literal: compute capability */
};

static const nvrm_chipset_chip tu10x_chipset[] = {
	CHIPSET(TU100),
	CHIPSET(TU102),
	CHIPSET(TU104),
	CHIPSET(TU106),
	CHIPSET(TU117),
	CHIPSET(TU116),
};

NVRM_CHIP_DEFINE(tu10x, TU100,
	CHAN_CLASSES(TURING_A, TURING_COMPUTE_A, KEPLER_INLINE_TO_MEMORY_B,
	    FERMI_TWOD_A, TURING_DMA_COPY_A, TURING_CHANNEL_GPFIFO_A),
	.usermode_class = TURING_USERMODE_A,
	.cs = &nvrm_cs_tu10x,
);
