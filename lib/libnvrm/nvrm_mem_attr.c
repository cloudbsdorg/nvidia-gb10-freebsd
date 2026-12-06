/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_attr.c - the memory attribute rule of a CPU mapping.
 */

#include "nvrm_mem_priv.h"

/* ---- the memory attribute rule ------------------------------------------ */

/*
 * What a CPU mapping of memory in this place gets (README, "Memory attributes
 * on arm64").  System memory is ordinary RAM: write-back.  Video memory is a
 * PCIe BAR: write-combining, which on arm64 is Normal non-cacheable, except
 * where the OS layer reports that it falls back to Device-nGnRE for write
 * combining (the Altra, hw.nvidia.altra_device_wc_active).  When the OS layer
 * does not say, the safe answer on arm64 is Device, which every access
 * pattern of the aligned kind survives.  Off arm64 the BAR is write-combined
 * and the MTRR or PAT policy keeps register pages safe.
 *
 * System memory that is not mapped cached (an import of an object its owner
 * made write-combined or uncached) gets what it is: write-combining, or for
 * uncached the Device rule on every host, which is the access pattern that is
 * safe for uncached memory everywhere.
 */
int
nvrm_cpu_attr_rule(int place, int coherency, int host_arm64,
    const nvrm_u64 *wc)
{
	if (place != NVRM_PLACE_VIDMEM) {
		if (coherency == NVRM_COH_UNCACHED)
			return (NVRM_ATTR_DEVICE);
		return (coherency == NVRM_COH_WC ? NVRM_ATTR_WC :
		    NVRM_ATTR_CACHED);
	}
	if (!host_arm64)
		return (NVRM_ATTR_WC);
	if (!NVRM_HAVE(*wc) || wc->value != 0)
		return (NVRM_ATTR_DEVICE);
	return (NVRM_ATTR_WC);
}
