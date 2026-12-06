/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem.c - the RM memory backend operations table.
 */

#include "nvrm_rm_priv.h"

#include "nvrm_rm_mem_priv.h"

int
nvrm_rmm_host_arm64(void)
{
#ifdef __aarch64__
	return (1);
#else
	return (0);
#endif
}

const nvrm_mem_ops nvrm_rm_mem_ops = {
	NVRM_MEM_OPS_COMMON(nvrm_rmm),
	.cpu_access = NULL,
};
