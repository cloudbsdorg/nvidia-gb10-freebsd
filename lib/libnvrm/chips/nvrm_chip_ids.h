/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chip_ids.h - what every chips/<family>/ file includes: the chip
 * registry types, the sizes the rows are written in, and the names of the
 * RM's architecture and implementation values (ctrl2080mc.h).  Not installed.
 */
#ifndef _NVRM_CHIP_IDS_H_
#define _NVRM_CHIP_IDS_H_

#include <sys/param.h>

#include <stdint.h>

#include <nvtypes.h>
#include <ctrl/ctrl2080/ctrl2080gr.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>

#include "nvrm_chip.h"

/* The shifts of a size written in KiB and in MiB. */
#define SIZE_KIB_SHIFT	10
#define SIZE_MIB_SHIFT	20
#define KiB(x)	((uint64_t)(x) << SIZE_KIB_SHIFT)
#define MiB(x)	((uint64_t)(x) << SIZE_MIB_SHIFT)

/* The RM's architecture and implementation value of a chip, by the name the
 * RM header gives it: ARCH(GB200), IMPL(GB202). */
#define ARCH(name)	NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_##name
#define IMPL(name)	NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_##name

/*
 * The rows of the chip data are written with these, so that a family says what
 * it has and the columns are named once, here.
 */

/* One chipset: the RM's implementation value of the chip by its name in the
 * RM header, and the name the library publishes (the name of the chip, or the
 * one given). */
#define CHIPSET(chip)	{ .implementation = IMPL(chip), .name = #chip }
#define CHIPSET_NAMED(chip, shown) \
	{ .implementation = IMPL(chip), .name = shown }

/* The SM version the RM answers for a chip, by the name the RM header gives
 * it: SMV(8_06) is NV2080_CTRL_GR_INFO_SM_VERSION_8_06.  It is the key to a
 * row of its own architecture, never a number the library computes with. */
#define SMV(name)	NV2080_CTRL_GR_INFO_SM_VERSION_##name

/* One compute capability row: the capability of one implementation of an
 * architecture, or of every implementation, with the SM version that
 * implementation answers. */
#define COMPUTE(arch, chip, maj, min, sm) \
	{ .architecture = ARCH(arch), .implementation = IMPL(chip), \
	  .major = (maj), .minor = (min), .rm_sm = SMV(sm) }
/* The same, for a row whose SM version a real card answered: sm_run names
 * the test boot. */
#define COMPUTE_MEASURED(arch, chip, maj, min, sm, run) \
	{ .architecture = ARCH(arch), .implementation = IMPL(chip), \
	  .major = (maj), .minor = (min), .rm_sm = SMV(sm), .sm_run = (run) }
/* Two implementations of one architecture that have the same capability and
 * the same SM version. */
#define COMPUTE_PAIR(arch, chip_a, chip_b, maj, min, sm) \
	COMPUTE(arch, chip_a, maj, min, sm), \
	COMPUTE(arch, chip_b, maj, min, sm)
#define COMPUTE_ALL(arch, maj, min, sm) \
	{ .architecture = ARCH(arch), .implementation = UINT64_MAX, \
	  .major = (maj), .minor = (min), .rm_sm = SMV(sm) }

/*
 * The limits of a multiprocessor, as several families share them: the thread
 * blocks it holds, the shared memory a work group may use and the sizes a
 * multiprocessor may be given (CUDA C++ Programming Guide, "Technical
 * Specifications per Compute Capability").  The name says the shared memory
 * a work group may use.  The sizes a multiprocessor may be given are the
 * capacities the guide names for the column; the public list holds
 * NVRM_MAX_SMEM of them, so the 196 KiB of 9.0 and 10.0 is left out (a
 * request between two entries is rounded up to the next one: a legal size,
 * not the smallest).  The numbers are the columns of the CUDA
 * Programming Guide tables of the compute capabilities (tests/libnvrm/
 * sm_limits_test.c holds them and proves each family against them); RM's own
 * value wins when it reports one.
 */
#define SM_LIMITS_99K(warps, blocks) \
	.max_warps_per_mp = (warps), \
	.max_blocks_per_mp = (blocks), \
	.max_smem_per_wg = KiB(99), \
	.sm_smem_sizes = { KiB(8), KiB(16), KiB(32), KiB(64), KiB(100) }
#define SM_LIMITS_163K \
	.max_warps_per_mp = 64, \
	.max_blocks_per_mp = 32,	/* literal: blocks per multiprocessor */ \
	.max_smem_per_wg = KiB(163), \
	.sm_smem_sizes = { KiB(8), KiB(16), KiB(32), KiB(64), KiB(100), \
	    KiB(132), KiB(164) }
#define SM_LIMITS_227K \
	.max_warps_per_mp = 64, \
	.max_blocks_per_mp = 32,	/* literal: blocks per multiprocessor */ \
	.max_smem_per_wg = KiB(227), \
	.sm_smem_sizes = { KiB(8), KiB(16), KiB(32), KiB(64), KiB(100), \
	    KiB(132), KiB(164), KiB(228) }
#define SM_LIMITS_64K \
	.max_warps_per_mp = 32, \
	.max_blocks_per_mp = 16,	/* literal: blocks per multiprocessor */ \
	.max_smem_per_wg = KiB(64), \
	.sm_smem_sizes = { KiB(32), KiB(64) }

/* The page sizes of a family: up to the 2 MiB big page, or up to 512 MiB. */
#define PAGE_SIZES_TO_2M	{ KiB(4), KiB(64), MiB(2) }
#define PAGE_SIZES_TO_512M	{ KiB(4), KiB(64), MiB(2), MiB(512) }

/* The chip a directory defines: its family rows, compute capability rows and
 * chipset names (the arrays NAME_families, NAME_compute and NAME_chipset of
 * the file), the architecture of its chipset names, and what follows (the
 * classes a channel binds, the launch row). */
#define NVRM_CHIP_DEFINE(name, arch_name, ...) \
const nvrm_chip nvrm_chip_##name = { \
	.dir = #name, \
	.families = name##_families, \
	.nfamilies = nitems(name##_families), \
	.compute = name##_compute, \
	.ncompute = nitems(name##_compute), \
	.chipset = { \
		.architecture = ARCH(arch_name), \
		.chips = name##_chipset, \
		.count = nitems(name##_chipset), \
	}, \
	__VA_ARGS__ \
}

extern const struct nvrm_cs_class nvrm_cs_tu10x;
extern const struct nvrm_cs_class nvrm_cs_ga10x;
extern const struct nvrm_cs_class nvrm_cs_ad10x;
extern const struct nvrm_cs_class nvrm_cs_gh100;
extern const struct nvrm_cs_class nvrm_cs_qmd5;

#endif /* _NVRM_CHIP_IDS_H_ */
