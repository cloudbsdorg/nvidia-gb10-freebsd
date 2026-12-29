/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <limits.h>
#include "t.h"

static void
check_error(CUstream stream, CUresult error)
{
	CUcontext ctx = NULL;
	unsigned int flags = CU_STREAM_NON_BLOCKING;
	int priority = INT_MAX;

	CHECK_EQ(cuStreamGetCtx(stream, &ctx), error);
	CHECK_EQ(cuStreamGetPriority(stream, &priority), error);
	CHECK_EQ(cuStreamGetFlags(stream, &flags), error);
	CHECK(ctx == NULL);
	CHECK_EQ(flags, CU_STREAM_NON_BLOCKING);
	CHECK_EQ(priority, INT_MAX);
}

static void
check_metadata(CUstream stream, CUcontext expected, unsigned int options,
    int effective)
{
	CUcontext ctx = NULL;
	unsigned int flags = UINT_MAX;
	int priority = INT_MAX;

	CHECK_EQ(cuStreamGetCtx(stream, &ctx), CUDA_SUCCESS);
	CHECK(ctx == expected);
	CHECK_EQ(cuStreamGetFlags(stream, &flags), CUDA_SUCCESS);
	CHECK_EQ(flags, options);
	CHECK_EQ(cuStreamGetPriority(stream, &priority), CUDA_SUCCESS);
	CHECK_EQ(priority, effective);
}

int
main(void)
{
	CUcontext ctx, other, popped;
	CUstream high, low;

	check_error(NULL, CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	check_error(NULL, CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuStreamGetCtx(NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuStreamGetPriority(NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuStreamGetFlags(NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	check_metadata(NULL, ctx, CU_STREAM_DEFAULT, CU_STREAM_PRIORITY_LEAST);
	CHECK_EQ(cuStreamCreateWithPriority(&high, CU_STREAM_NON_BLOCKING,
	    INT_MIN), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreateWithPriority(&low, CU_STREAM_DEFAULT,
	    INT_MAX), CUDA_SUCCESS);
	check_metadata(high, ctx, CU_STREAM_NON_BLOCKING,
	    CU_STREAM_PRIORITY_GREATEST);
	check_metadata(low, ctx, CU_STREAM_DEFAULT, CU_STREAM_PRIORITY_LEAST);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 1), CUDA_SUCCESS);
	check_metadata(NULL, other, CU_STREAM_DEFAULT, CU_STREAM_PRIORITY_LEAST);
	check_metadata(high, ctx, CU_STREAM_NON_BLOCKING,
	    CU_STREAM_PRIORITY_GREATEST);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_SUCCESS);
	check_metadata(low, ctx, CU_STREAM_DEFAULT, CU_STREAM_PRIORITY_LEAST);
	CHECK_EQ(cuCtxPushCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(high), CUDA_SUCCESS);
	check_error(high, CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	check_error(low, CUDA_ERROR_INVALID_HANDLE);
	return (t_done("Stream metadata"));
}
