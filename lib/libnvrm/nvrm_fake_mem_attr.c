/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_attr.c - the host and the attribute check of the fake memory
 *   model.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_fake_mem_priv.h"

/* ---- the host and the attribute check ------------------------------------ */

int
nvrm_fake_host_arm64(void)
{
	const char *h = getenv("NVRM_FAKE_HOST");

	if (h != NULL && strcmp(h, "arm64") == 0)
		return (1);
	if (h != NULL && strcmp(h, "amd64") == 0)
		return (0);
#ifdef __aarch64__
	return (1);
#else
	return (0);
#endif
}

int
nvrm_fake_cpu_access(int attr, const volatile void *p, unsigned w, int write)
{
	(void)write;
	nvrm_fake_mem_st.n_checked++;
	if (attr != NVRM_ATTR_DEVICE)
		return (0);
	if (w == 0 || w > ACCESS_MAX_WIDTH || (w & (w - 1)) != 0 ||
	    ((uintptr_t)p & (w - 1)) != 0) {
		nvrm_fake_mem_st.n_traps++;
		return (-1);
	}
	return (0);
}

const nvrm_mem_ops nvrm_fake_mem_ops = {
	NVRM_MEM_OPS_COMMON(nvrm_fake)
	.cpu_access = nvrm_fake_cpu_access,
};
