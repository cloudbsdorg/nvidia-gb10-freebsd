/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_platform_arm64.c - the arm64 host: a CPU mapping of video memory (a PCIe
 * BAR) is write-combining, which on arm64 is Normal non-cacheable, except
 * where the OS layer reports that write combining falls back to the Device
 * attribute (hw.nvidia.altra_device_wc_active reads that for the Altra's PCIe
 * host).  When the OS layer does not say, the safe answer on arm64 is Device,
 * which every access pattern of the aligned kind survives.
 */
#include "../../nvrm_platform.h"
#include "../../nvrm_internal.h"

static int
arm64_vidmem_attr(const nvrm_u64 *device_wc)
{
	if (!NVRM_HAVE(*device_wc) || device_wc->value != 0)
		return (NVRM_ATTR_DEVICE);
	return (NVRM_ATTR_WC);
}

const nvrm_platform nvrm_platform_arm64 = {
#ifdef __aarch64__
	.native = true,
#endif
	.vidmem_attr = arm64_vidmem_attr,
};
