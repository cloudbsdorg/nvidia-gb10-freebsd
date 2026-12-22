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

/* The host the attribute rule sees: NVRM_FAKE_HOST names a platform; any
 * other value (or none) is the host the library runs on. */
const nvrm_platform *
nvrm_fake_host(void)
{
	const char *h = getenv("NVRM_FAKE_HOST");
	const nvrm_platform *p = h != NULL ? nvrm_platform_by_name(h) : NULL;

	return (p != NULL ? p : nvrm_platform_host());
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
	.uvm = &nvrm_fake_uvm_ops,
};
