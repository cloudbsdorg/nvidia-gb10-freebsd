/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem.c - the RM memory backend operations table.
 */

#include "nvrm_rm_priv.h"

#include "nvrm_rm_mem_priv.h"

/* The RM backend runs on the host it was built for. */
const nvrm_platform *
nvrm_rmm_host(void)
{
	return (nvrm_platform_host());
}

const nvrm_mem_ops nvrm_rm_mem_ops = {
	NVRM_MEM_OPS_COMMON(nvrm_rmm)
	.cpu_access = NULL,
	.uvm = &nvrm_rm_uvm_ops,
};
