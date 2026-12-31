/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_profiles.c - the profiles of the fake backend: made-up examples
 * shaped like parts we have seen, with synthetic values; they are not
 * measurements.  They are test data: this file is linked into the test builds
 * of libnvrm and of its tools (make NVRM_FAKE_FIXTURES=<this file>) and into
 * no installed library.  The profiles are discrete, ga106m, unified, untabled,
 * unknown, gb100, sparse and altra; the altra profile is meant to run with
 * NVRM_FAKE_HOST=arm64.  The list is checked against the room of the
 * message about an unknown name (NVRM_FAKE_PROFILES_MAX) at build time.
 */
#include <stdint.h>

#include "nvrm_fake_priv.h"


/* The classes of the RTX 3060 Laptop GPU (GA106M) the library and its tests ask
 * for, taken from the 120 the card listed at the test boot of 2026-12-29
 * (nvrm-info, RM 580.178.04): the device and the
 * subdevice, the channel class, compute, 3D, copy, 2D and inline-to-memory
 * classes of the family, and the usermode classes of it and the ones before. */
static const uint32_t classes_ga106m[] = {
    0x2080, 0xa140, 0x80, 0xc361, 0xc797, 0xc56f, 0xc7c0, 0xc7b5,
    0xc561, 0x902d, 0xc461 };

/* The classes of a GB20x part: the channel, the compute, the 3D and the
 * copy class, the 2D class, the inline-to-memory class and the video
 * decoder. */
static const uint32_t classes_b[] = { 0x0080, 0x2080, 0xca6f, 0xcec0, 0xce97,
    0xcab5, 0x902d, 0xcd40, 0xceb0 };
/* The classes of a GB100 part: with the inline-to-memory class. */
static const uint32_t classes_gb100[] = { 0x0080, 0x2080, 0xc96f, 0xcdc0,
    0xcd97, 0xc9b5, 0x902d, 0xcd40, 0xcdb0 };
static const uint32_t classes_unknown[] = { 0x0080, 0x2080, 0x1234, 0x5678 };
/* A part whose class list has the channel class and no engine class: an
 * engine it is asked for is not there. */
/* (0x006f is a number of the channel family below the class numbers: it is
 * passed over.) */
/* A class list that is there and holds nothing. */
static const uint32_t classes_empty[] = { 0 };
static const uint32_t classes_bare[] = { 0x0080, 0x2080, 0x006f, 0xca6f };

#define PCI(dom, bus, slot, ven, dev, sven, sdev, rev) \
	[NVRM_P_PCI_DOMAIN] = (dom), [NVRM_P_PCI_BUS] = (bus), \
	[NVRM_P_PCI_SLOT] = (slot), [NVRM_P_PCI_FUNCTION] = 0, \
	[NVRM_P_PCI_VENDOR] = (ven), [NVRM_P_PCI_DEVICE] = (dev), \
	[NVRM_P_PCI_SUBSYSTEM_VENDOR] = (sven), \
	[NVRM_P_PCI_SUBSYSTEM_DEVICE] = (sdev), [NVRM_P_PCI_REVISION] = (rev)

/*
 * The monitor values of the profiles: made-up examples, not measurements.
 * The discrete one is shaped like a card with 16 GiB of video memory; the
 * unified one has no local memory at all; the sparse one has no control
 * for the clocks, the power, the temperature and no sample yet.
 */
static const nvrm_fake_monitor mon_full = {
	.util = { 37, 12, 0, 0 },
	.memory_total = 17179869184ULL,	/* 16 GiB */
	.memory_used = 4294967296ULL,	/* 4 GiB */
	.memory_free = 12884901888ULL,	/* 12 GiB */
	.clock_sm = 2415,
	.clock_memory = 14001,
	.clock_video = 2100,
	.power_draw = 118000,
	.power_limit = 200000,
	.temperature_gpu = 47,
	.temperature_memory = 41,
	.ecc_corrected = 3,
	.ecc_uncorrected = 0,
	.xid_last = 0,
	.xid_count = 0,
	.pstate = 0,
	.nprocs = 2,
	.procs = {
		{ 4242, NVRM_ENGINE_GRAPHICS, 37, "gpu-demo" },
		{ 4343, NVRM_ENGINE_MEMORY, 12, "llama-bench" },
	},
};

static const nvrm_fake_monitor mon_unified = {
	.util = { 4, 1, 0, 0 },
	.memory_total = 0,
	.memory_used = 0,
	.memory_free = 0,
	.clock_sm = 1200,
	.clock_memory = 6000,
	.clock_video = 900,
	.power_draw = 15000,
	.power_limit = 30000,
	.temperature_gpu = 52,
	.temperature_memory = 48,
	.ecc_corrected = 0,
	.ecc_uncorrected = 0,
	.xid_last = 0,
	.xid_count = 0,
	.pstate = 0,
	.nprocs = 0,
};

static const nvrm_fake_monitor mon_sparse = {
	.flags = NVRM_FAKE_MON_NO_SAMPLE | NVRM_FAKE_MON_NO_CLOCKS |
	    NVRM_FAKE_MON_NO_POWER | NVRM_FAKE_MON_NO_TEMP,
	.memory_total = 17179869184ULL,
	.memory_used = 0,
	.memory_free = 17179869184ULL,
	.ecc_corrected = 0,
	.ecc_uncorrected = 0,
	.xid_last = 0,
	.xid_count = 0,
	.pstate = 0,
	.nprocs = 0,
};

/* CPD-OFF -- profile data: tables of synthetic values, one row per property */
static const fake_profile profiles[] = {
	{
		.name = "discrete",
		.va_bits = 57,	/* Blackwell: GMMU format version 3 */
		.val = {
			PCI(0, 13, 0, 0x10de, 0x2d04, 0x1462, 0x5351, 0xa1),
			[NVRM_P_ARCHITECTURE] = 0x1b0,
			[NVRM_P_IMPLEMENTATION] = 6,
			[NVRM_P_SM_VERSION] = 0x0a04,
			[NVRM_P_SM_PER_TPC] = 2,
			[NVRM_P_GPC_MASK] = 0x7,
			[NVRM_P_VRAM_KB] = 16ULL * 1024 * 1024,
			[NVRM_P_BAR1_KB] = 16ULL * 1024 * 1024,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_MIB(512),
			[NVRM_P_MAX_WARPS_PER_MP] = 48,
			[NVRM_P_VRAM_HEAP] = FAKE_MIB(16),
			[NVRM_P_VRAM_FREE] = FAKE_MIB(12),
			[NVRM_P_CAP_DMABUF] = 1,
			[NVRM_P_CAP_DISPLAY] = 1,
		},
		.tpc_mask = { 0x3f, 0x3f, 0x3f },
		.fail = { [NVRM_P_NUMA_NODE] = NVRM_R_NO_NUMA,
		    [NVRM_P_CAP_OS_DEVICE_WC] = NVRM_R_OS_NOT_REPORTED },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000a1",
		.vbios = "96.06.1e.00.4a",
		.gsp_firmware = "580.178.04",
		.device_name = "NVIDIA Test Graphics Adapter",
		.classes = classes_b,
		.nclasses = sizeof(classes_b) / sizeof(classes_b[0]),
		.mon = mon_full,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},
	{
		/*
		 * GA106M, the GeForce RTX 3060 Laptop GPU: MEASURED.  Every value
		 * below is what nvrm-info printed on the card at the test boot of
		 * 2026-12-29 (RM 580.178.04) unless it is said synthetic: PCI
		 * 10de:2520, subsystem 1028:0a5d, revision a1; architecture 0x170,
		 * implementation 6; 3 GPCs, 15 TPCs, 2 SMs for each TPC = 30 SMs;
		 * 6 GiB of video memory (6442450944) of which 6086262784 free,
		 * BAR1 8 GiB; the largest page the RM reports 512 MiB (the family row
		 * offers 4 KiB, 64 KiB and 2 MiB); 48 warps; the zcull alignment and
		 * header sizes; the vbios and the device name; the classes (the ones the
		 * library asks for, of the 120 the card listed: classes_ga106m); the VA space 0x100000 to 0x1fffffff00000 (49 bits).
		 * Synthetic: the UUID (the card's own is not kept), the monitor, the
		 * heap/free pair other than the one measured, the tpc masks (counts
		 * measured, bit positions made up).  No numa node and no wc report,
		 * as the card said.
		 */
		.name = "ga106m",
		.va_bits = 49,
		/* MEASURED: what the RM asks of a fixed reservation on this card is
		 * a multiple of 64 KiB (va_probe at the test boot of 2026-12-31,
		 * host results boot-bisect: blocks of 64 KiB, 128 KiB and 2 MiB
		 * are taken, the 4 KiB aligned ring after a 40 KiB area is refused
		 * with RM status 0x1a).  The card does not say the big page size
		 * and the compression page size apart: the big page size is
		 * taken as the granule, the larger of the two being what the RM
		 * uses for the alignment). */
		.va_big_page = 64 * 1024,
		.va_granule = 64 * 1024,
		.val = {
			PCI(0, 1, 0, 0x10de, 0x2520, 0x1028, 0x0a5d, 0xa1),
			[NVRM_P_ARCHITECTURE] = 0x170,
			[NVRM_P_IMPLEMENTATION] = 6,
			[NVRM_P_SM_VERSION] = 0x0806,
			[NVRM_P_SM_PER_TPC] = 2,
			[NVRM_P_GPC_MASK] = 0x7,
			[NVRM_P_VRAM_KB] = 6442450944ULL / 1024,
			[NVRM_P_BAR1_KB] = 8589934592ULL / 1024,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_MIB(512),
			[NVRM_P_MAX_WARPS_PER_MP] = 48,
			[NVRM_P_VRAM_HEAP] = 6086262784ULL / 1024,
			[NVRM_P_VRAM_FREE] = 6086262784ULL / 1024,
			[NVRM_P_CAP_DISPLAY] = 1,
		},
		.tpc_mask = { 0x1f, 0x1f, 0x1f },
		.fail = { [NVRM_P_NUMA_NODE] = NVRM_R_NO_NUMA,
		    [NVRM_P_CAP_OS_DEVICE_WC] = NVRM_R_OS_NOT_REPORTED },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000e4",
		.vbios = "94.06.19.00.68",
		.gsp_firmware = "580.178.04",
		.device_name = "NVIDIA GeForce RTX 3060 Laptop GPU",
		.classes = classes_ga106m,
		.nclasses = sizeof(classes_ga106m) / sizeof(classes_ga106m[0]),
		.mon = mon_full,
		.zcull = { 240, 32, 5120, 96, 224, 1344 },
		.atom_size = 64,
	},
	{
		.name = "unified",
		.va_bits = 57,	/* Blackwell: GMMU format version 3 */
		.val = {
			PCI(0, 1, 0, 0x10de, 0x2e12, 0x10de, 0x0000, 0xa1),
			[NVRM_P_ARCHITECTURE] = 0x1b0,
			[NVRM_P_IMPLEMENTATION] = 0xb,
			[NVRM_P_SM_VERSION] = 0x0c01,
			[NVRM_P_SM_PER_TPC] = 2,
			[NVRM_P_GPC_MASK] = 0x3,
			[NVRM_P_VRAM_KB] = 0,
			[NVRM_P_BAR1_KB] = 0,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_MIB(2),
			[NVRM_P_NUMA_NODE] = 0,
			[NVRM_P_MAX_WARPS_PER_MP] = 48,
			[NVRM_P_VRAM_HEAP] = 0,
			[NVRM_P_VRAM_FREE] = 0,
			[NVRM_P_CAP_DMABUF] = 1,
			[NVRM_P_CAP_SOC] = 1,
			[NVRM_P_CAP_COHERENT_MEMORY] = 1,
			[NVRM_P_CAP_OS_DEVICE_WC] = 1,
		},
		.tpc_mask = { 0x1ff, 0xff },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000b2",
		.vbios = "97.06.1e.00.4a",
		.gsp_firmware = "580.178.04",
		.device_name = "NVIDIA Test Unified Adapter",
		/* 128 GiB of memory the GPU shares with the host, as a
		 * unified part has: the size is that of the profile */
		.system_bytes = FAKE_MIB(131072),
		.classes = classes_b,
		.nclasses = sizeof(classes_b) / sizeof(classes_b[0]),
		.mon = mon_unified,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},
	{
		/* GB20C: architecture and implementation known, no compute
		 * table
		 * row, so compute capability is family_unknown. */
		.name = "untabled",
		.va_bits = 57,	/* Blackwell: GMMU format version 3 */
		.val = {
			PCI(0, 2, 0, 0x10de, 0x2e13, 0x10de, 0x0000, 0xa1),
			[NVRM_P_ARCHITECTURE] = 0x1b0,
			[NVRM_P_IMPLEMENTATION] = 0xc,
			[NVRM_P_SM_VERSION] = 0x0a04,
			[NVRM_P_SM_PER_TPC] = 2,
			[NVRM_P_GPC_MASK] = 0x1,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_MIB(2),
		},
		.tpc_mask = { 0x1 },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000c2",
		.device_name = "NVIDIA Test Untabled Adapter",
		.classes = classes_b,
		.nclasses = sizeof(classes_b) / sizeof(classes_b[0]),
		.mon = mon_full,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},
	{
		/* A GPU the chip family table does not know. */
		.name = "unknown",
		.val = {
			PCI(0, 14, 0, 0x10de, 0x9999, 0x10de, 0x0001, 0x01),
			[NVRM_P_ARCHITECTURE] = 0xfff0,
			[NVRM_P_IMPLEMENTATION] = 1,
			[NVRM_P_SM_VERSION] = 0x0d02,
			[NVRM_P_SM_PER_TPC] = 1,
			[NVRM_P_GPC_MASK] = 0x1,
			[NVRM_P_VRAM_KB] = 1024,
			[NVRM_P_BAR1_KB] = 256 * 1024,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_KIB(64),
		},
		.tpc_mask = { 0x1 },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000c3",
		.device_name = "NVIDIA Test Unknown Adapter",
		.classes = classes_unknown,
		.nclasses = sizeof(classes_unknown) / sizeof(classes_unknown[0]),
		.mon = mon_full,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},
	{
		/* A GB100 part: the family with the inline-to-memory class. */
		.name = "gb100",
		.va_bits = 57,	/* Blackwell: GMMU format version 3 */
		.val = {
			PCI(0, 3, 0, 0x10de, 0x2e10, 0x10de, 0x0000, 0xa1),
			[NVRM_P_ARCHITECTURE] = 0x1a0,
			[NVRM_P_IMPLEMENTATION] = 0,
			[NVRM_P_SM_VERSION] = 0x0a00,
			[NVRM_P_SM_PER_TPC] = 2,
			[NVRM_P_GPC_MASK] = 0x1,
			[NVRM_P_VRAM_KB] = 0,
			[NVRM_P_BAR1_KB] = 0,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_MIB(2),
			[NVRM_P_MAX_WARPS_PER_MP] = 64,
			[NVRM_P_VRAM_HEAP] = 0,
			[NVRM_P_VRAM_FREE] = 0,
			[NVRM_P_NUMA_NODE] = 0,
			[NVRM_P_CAP_SOC] = 1,
			[NVRM_P_CAP_COHERENT_MEMORY] = 1,
		},
		.tpc_mask = { 0x1ff },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000d4",
		.vbios = "97.06.1e.00.4a",
		.gsp_firmware = "580.178.04",
		.device_name = "NVIDIA Test System-on-Chip Adapter",
		.classes = classes_gb100,
		.nclasses = sizeof(classes_gb100) / sizeof(classes_gb100[0]),
		.mon = mon_full,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},
	{
		/* Everything optional is missing: the reasons are the output.
		 * */
		.name = "sparse",
		.val = { 0 },
		.fail = {
			[NVRM_P_PCI_DOMAIN] = NVRM_R_OS_NOT_REPORTED,
			[NVRM_P_PCI_BUS] = NVRM_R_OS_NOT_REPORTED,
			[NVRM_P_PCI_SLOT] = NVRM_R_OS_NOT_REPORTED,
			[NVRM_P_PCI_FUNCTION] = NVRM_R_OS_NOT_REPORTED,
			[NVRM_P_PCI_VENDOR] = NVRM_R_OS_NOT_REPORTED,
			[NVRM_P_PCI_DEVICE] = NVRM_R_OS_NOT_REPORTED,
			[NVRM_P_PCI_SUBSYSTEM_VENDOR] = NVRM_R_RM_FAILED,
			[NVRM_P_PCI_SUBSYSTEM_DEVICE] = NVRM_R_RM_FAILED,
			[NVRM_P_PCI_REVISION] = NVRM_R_RM_FAILED,
			[NVRM_P_ARCHITECTURE] = NVRM_R_RM_FAILED,
			[NVRM_P_IMPLEMENTATION] = NVRM_R_RM_FAILED,
			[NVRM_P_SM_VERSION] = NVRM_R_RM_UNSUPPORTED,
			[NVRM_P_SM_PER_TPC] = NVRM_R_RM_FAILED,
			[NVRM_P_GPC_MASK] = NVRM_R_RM_FAILED,
			[NVRM_P_TPC_MASK] = NVRM_R_RM_FAILED,
			[NVRM_P_VRAM_KB] = NVRM_R_RM_FAILED,
			[NVRM_P_BAR1_KB] = NVRM_R_RM_FAILED,
			[NVRM_P_MAX_PAGE_SIZE] = NVRM_R_RM_UNSUPPORTED,
			[NVRM_P_NUMA_NODE] = NVRM_R_NO_NUMA,
			[NVRM_P_MAX_WARPS_PER_MP] = NVRM_R_RM_UNSUPPORTED,
			[NVRM_P_VRAM_HEAP] = NVRM_R_RM_FAILED,
			[NVRM_P_VRAM_FREE] = NVRM_R_RM_FAILED,
			[NVRM_P_CAP_DMABUF] = NVRM_R_BACKEND_NONE,
			[NVRM_P_CAP_ATS] = NVRM_R_BACKEND_NONE,
			[NVRM_P_CAP_SELF_HOSTED] = NVRM_R_BACKEND_NONE,
			[NVRM_P_CAP_DISPLAY] = NVRM_R_BACKEND_NONE,
			[NVRM_P_CAP_SOC] = NVRM_R_BACKEND_NONE,
			[NVRM_P_CAP_COHERENT_MEMORY] = NVRM_R_BACKEND_NONE,
			[NVRM_P_CAP_OS_DEVICE_WC] = NVRM_R_BACKEND_NONE,
		},
		.uuid = NULL,
		.device_name = NULL,
		.sfail = {
			[NVRM_SP_GSP_FIRMWARE] = NVRM_R_RM_UNSUPPORTED,
			[NVRM_SP_DEVICE_NAME] = NVRM_R_RM_FAILED,
		},
		.classes = NULL, .nclasses = 0,
		.classes_fail = NVRM_R_RM_FAILED,
		.mon = mon_sparse,
		.zcull_fail = NVRM_R_RM_FAILED,
		.atom_fail = NVRM_R_OS_NOT_REPORTED,
	},
	{
		/* A discrete GPU on a host whose OS layer maps device memory
		 * write-combined as Device-nGnRE (the Ampere Altra,
		 * hw.nvidia.altra_device_wc_active is 1): a BAR of 256 MiB, and
		 * CPU maps of video memory that allow only aligned accesses of
		 * 1, 2, 4 and 8 bytes.  Run it with NVRM_FAKE_HOST=arm64. */
		.name = "altra",
		.va_bits = 57,	/* Blackwell: GMMU format version 3 */
		.val = {
			PCI(0, 13, 0, 0x10de, 0x2d04, 0x1462, 0x5351, 0xa1),
			[NVRM_P_ARCHITECTURE] = 0x1b0,
			[NVRM_P_IMPLEMENTATION] = 6,
			[NVRM_P_SM_VERSION] = 0x0a04,
			[NVRM_P_SM_PER_TPC] = 2,
			[NVRM_P_GPC_MASK] = 0x7,
			[NVRM_P_VRAM_KB] = 16ULL * 1024 * 1024,
			[NVRM_P_BAR1_KB] = 256 * 1024,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_MIB(512),
			[NVRM_P_MAX_WARPS_PER_MP] = 48,
			[NVRM_P_VRAM_HEAP] = FAKE_MIB(16),
			[NVRM_P_VRAM_FREE] = FAKE_MIB(12),
			[NVRM_P_CAP_DMABUF] = 1,
			[NVRM_P_CAP_DISPLAY] = 1,
			[NVRM_P_CAP_OS_DEVICE_WC] = 1,
		},
		.tpc_mask = { 0x3f, 0x3f, 0x3f },
		.fail = { [NVRM_P_NUMA_NODE] = NVRM_R_NO_NUMA },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000e5",
		.vbios = "96.06.1e.00.4a",
		.gsp_firmware = "580.178.04",
		.device_name = "NVIDIA Test Altra Adapter",
		.classes = classes_b,
		.nclasses = sizeof(classes_b) / sizeof(classes_b[0]),
		.mon = mon_full,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},
	{
		/* A GB20x part that has the channel class and no engine class. */
		.name = "bare",
		.val = {
			PCI(0, 15, 0, 0x10de, 0x2d04, 0x10de, 0x0002, 0x01),
			[NVRM_P_ARCHITECTURE] = 0x1b0,
			[NVRM_P_IMPLEMENTATION] = 6,
			[NVRM_P_SM_VERSION] = 0x0d02,
			[NVRM_P_SM_PER_TPC] = 1,
			[NVRM_P_GPC_MASK] = 0x1,
			[NVRM_P_VRAM_KB] = 1024,
			[NVRM_P_BAR1_KB] = 256 * 1024,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_KIB(64),
		},
		.tpc_mask = { 0x1 },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000c4",
		.device_name = "NVIDIA Test Bare Adapter",
		.classes = classes_bare,
		.nclasses = sizeof(classes_bare) / sizeof(classes_bare[0]),
		.mon = mon_full,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},	{
		/* A GB20x part whose class list is there and empty. */
		.name = "emptylist",
		.val = {
			PCI(0, 16, 0, 0x10de, 0x2d04, 0x10de, 0x0002, 0x01),
			[NVRM_P_ARCHITECTURE] = 0x1b0,
			[NVRM_P_IMPLEMENTATION] = 6,
			[NVRM_P_SM_VERSION] = 0x0d02,
			[NVRM_P_SM_PER_TPC] = 1,
			[NVRM_P_GPC_MASK] = 0x1,
			[NVRM_P_VRAM_KB] = 1024,
			[NVRM_P_BAR1_KB] = 256 * 1024,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_KIB(64),
		},
		.tpc_mask = { 0x1 },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000c5",
		.device_name = "NVIDIA Test Empty Adapter",
		.classes = classes_empty,
		.nclasses = 0,
		.mon = mon_full,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},
	{
		/* A GB20x part whose address space is 8 MiB: too small to spare
		 * the low window of a client. */
		.name = "tinyva",
		.val = {
			PCI(0, 17, 0, 0x10de, 0x2d04, 0x10de, 0x0002, 0x01),
			[NVRM_P_ARCHITECTURE] = 0x1b0,
			[NVRM_P_IMPLEMENTATION] = 6,
			[NVRM_P_SM_VERSION] = 0x0d02,
			[NVRM_P_SM_PER_TPC] = 1,
			[NVRM_P_GPC_MASK] = 0x1,
			[NVRM_P_VRAM_KB] = 1024,
			[NVRM_P_BAR1_KB] = 256 * 1024,
			[NVRM_P_MAX_PAGE_SIZE] = FAKE_KIB(64),
		},
		.va_bits = 23,
		.tpc_mask = { 0x1 },
		.uuid = "GPU-00000000-0000-4000-8000-0000000000c6",
		.device_name = "NVIDIA Test Tiny Space Adapter",
		.classes = classes_b,
		.nclasses = sizeof(classes_b) / sizeof(classes_b[0]),
		.mon = mon_full,
		.zcull = { 64, 32, 1024, 64, 32, 16 },
		.atom_size = 64,
	},
};
/* CPD-ON */

const fake_profile *const nvrm_fake_profiles = profiles;
const char *const nvrm_fake_profile_default = "discrete";
const unsigned nvrm_fake_profile_total = sizeof(profiles) / sizeof(profiles[0]);
_Static_assert(sizeof(profiles) / sizeof(profiles[0]) <= NVRM_FAKE_PROFILES_MAX,
    "the table holds more profiles than the message about an unknown one has room for");
