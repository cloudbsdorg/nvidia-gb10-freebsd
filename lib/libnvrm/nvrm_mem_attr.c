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
 * PCIe BAR: its attribute is the host platform's (platform/<arch>/): write
 * combining, or the Device attribute where write combining is not safe.  The
 * rule here names no architecture.
 *
 * System memory that is not mapped cached (an import of an object its owner
 * made write-combined or uncached) gets what it is: write-combining, or for
 * uncached the Device rule on every host, which is the access pattern that is
 * safe for uncached memory everywhere.
 */
int
nvrm_cpu_attr_rule(int place, int coherency, const nvrm_platform *host,
    const nvrm_u64 *wc)
{
	if (place != NVRM_PLACE_VIDMEM) {
		if (coherency == NVRM_COH_UNCACHED)
			return (NVRM_ATTR_DEVICE);
		return (coherency == NVRM_COH_WC ? NVRM_ATTR_WC :
		    NVRM_ATTR_CACHED);
	}
	return (host->vidmem_attr(wc));
}
