/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_platform_amd64.c - the amd64 host, and the host of any architecture the
 * library has no platform for: a CPU mapping of video memory is write-combined
 * and the MTRR or PAT policy keeps register pages safe.
 */
#include "../../nvrm_platform.h"
#include "../../nvrm_internal.h"

static int
amd64_vidmem_attr(const nvrm_u64 *device_wc)
{
	return (NVRM_ATTR_WC);
}

const nvrm_platform nvrm_platform_amd64 = {
#ifdef __amd64__
	.native = true,
#endif
	.fallback = true,
	.vidmem_attr = amd64_vidmem_attr,
};
