/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_leak.c - the cycles that must leave nothing behind: one
 * complete cycle and one that is abandoned half done.
 */
#include <stdint.h>
#include <stdlib.h>

#include <cuda.h>

#include "t_shared.h"
#include "robust_test_internal.h"

void
fake_cycle(void)
{
	ROBUST_TEST_T_DONE_IS_USED();
	CUcontext ctx = NULL;
	CUdeviceptr p = 0, q = 0;
	CUmodule m = NULL;
	CUfunction f = NULL;
	void *h = NULL, *args[2];
	uint32_t count = 8;
	char host[8] = { 0 };

	args[0] = &p;
	args[1] = &count;
	if (cuCtxCreate(&ctx, 0, 0) != CUDA_SUCCESS ||
	    cuCtxSetCurrent(ctx) != CUDA_SUCCESS) {
		CHECK(0);
		return;
	}
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(p, host, sizeof(host)), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	CHECK_EQ(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL),
	    CUDA_SUCCESS);
	/* a launch that is refused (no arguments for a kernel that has
	 * some), a name the module lacks and a size of zero leave nothing
	 * behind either */
	CHECK(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL)
	    != CUDA_SUCCESS);
	CHECK(cuModuleGetFunction(&f, m, "nothing") != CUDA_SUCCESS);
	CHECK(cuMemAlloc(&q, 0) != CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
#ifdef ROBUST_MUTANT_LEAK
	(void)malloc(256);	/* the mutant: every cycle leaves a block */
#endif
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* A cycle that is left half done: the context goes with its module and its
 * memory, which are never freed by the caller. */
void
fake_cycle_abandoned(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0;
	CUmodule m = NULL;
	void *h = NULL;

	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

