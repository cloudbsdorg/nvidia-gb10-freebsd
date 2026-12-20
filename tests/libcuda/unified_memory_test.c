/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <limits.h>
#include "t.h"

static CUdeviceptr
address(void *p)
{
	return ((CUdeviceptr)(uintptr_t)p);
}

int
main(void)
{
	char input[] = "unified copy";
	char output[sizeof(input)] = { 0 };
	unsigned int flags = UINT_MAX;
	CUdeviceptr a, b;
	CUcontext ctx, other;
	void *host = NULL;

	CHECK_EQ(cuMemcpy(0, 0, 0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuMemHostGetFlags(&flags, input), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy(0, 0, 0), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemHostGetFlags(&flags, input), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetFlags(NULL, input), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostGetFlags(&flags, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostGetFlags(&flags, input), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(input, sizeof(input), 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetFlags(&flags, input), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(flags, UINT_MAX);
	CHECK_EQ(cuMemHostAlloc(&host, sizeof(input), 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetFlags(&flags, host), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetFlags(&flags, host), CUDA_SUCCESS);
	CHECK_EQ(flags, 0);
	CHECK_EQ(cuMemAlloc(&a, sizeof(input)), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&b, sizeof(input)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy(0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy(0, a, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy(a, 0, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy(a, address(input), sizeof(input) + 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy(a, address(input), sizeof(input)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy(b, a, sizeof(input)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy(address(host), b, sizeof(input)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy(address(output), address(host), sizeof(input)), CUDA_SUCCESS);
	CHECK_EQ(memcmp(input, output, sizeof(input)), 0);
	CHECK_EQ(cuMemFree(a), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(b), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(input), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy(address(output), address(input), sizeof(input)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("Unified copies and host allocation flags"));
}
