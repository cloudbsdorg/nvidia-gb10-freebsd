/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ad10x.c - the AD10x chip family: its family rows, compute capabilities and
 * chipset names (see nvrm_chip.h).  Every class is named by the class header
 * of open-gpu-kernel-modules, every architecture and implementation by
 * ctrl2080mc.h.
 */
#include "../nvrm_chip_ids.h"

#include <class/cl902d.h>
#include <class/cla140.h>
#include <class/clc561.h>
#include <class/clc56f.h>
#include <class/clc7b5.h>
#include <class/clc997.h>
#include <class/clc9b0.h>
#include <class/clc9c0.h>

static const nvrm_family ad10x_families[] = {
	{
		.name = "AD10x",
		.cls_gpfifo = AMPERE_CHANNEL_GPFIFO_A,
		.cls_compute = ADA_COMPUTE_A,
		.cls_eng3d = ADA_A,
		.cls_copy = AMPERE_DMA_COPY_B,
		.cls_eng2d = FERMI_TWOD_A,
		.cls_vdec = NVC9B0_VIDEO_DECODER,
		SM_LIMITS_99K(48, 24),
		.page_sizes = PAGE_SIZES_TO_2M,
	},
};

static const nvrm_compute_row ad10x_compute[] = {
	COMPUTE_ALL(AD100, 8, 9),	/* literal: compute capability */
};

static const nvrm_chipset_chip ad10x_chipset[] = {
	CHIPSET(AD100),
	CHIPSET(AD101),
	CHIPSET(AD102),
	CHIPSET(AD103),
	CHIPSET(AD104),
	CHIPSET(AD106),
	CHIPSET(AD107),
	CHIPSET(AD10B),
};

NVRM_CHIP_DEFINE(ad10x, AD100,
	CHAN_CLASSES(ADA_A, ADA_COMPUTE_A, KEPLER_INLINE_TO_MEMORY_B, FERMI_TWOD_A,
	    AMPERE_DMA_COPY_B, AMPERE_CHANNEL_GPFIFO_A),
	.usermode_class = AMPERE_USERMODE_A,
	.cs = &nvrm_cs_ad10x,
);
