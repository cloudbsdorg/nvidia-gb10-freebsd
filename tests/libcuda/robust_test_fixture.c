/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_fixture.c - the fixtures the units of the robust test
 * share: the kernel text the fake backend loads, the answer of the
 * compiler of the nvrm half, and the maker of a context of the fake
 * backend.
 */
#include <cuda.h>

#include "t_shared.h"
#include "robust_test_internal.h"

const char kernel_ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    ".visible .entry k(\n"
    "\t.param .u64 k_param_0,\n"
    "\t.param .u32 k_param_1\n"
    ")\n{\n\tret;\n}\n";

/* What the compiler of the nvrm half answers: the code of entry k. */
const char nv_answer[] = "NVPTXIMG 1\nentry k 2 4 0 0\nXY\nend\n";

/* A context of the fake backend, made current. */
CUcontext
make_context(void)
{
	CUcontext ctx = NULL;

	ROBUST_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	return (ctx);
}
