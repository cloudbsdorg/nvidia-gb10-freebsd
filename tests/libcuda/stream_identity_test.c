/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "t.h"
#ifdef CUDA_NATIVE_TESTING
#include <limits.h>
#include "cuda_registry_internal.h"
#endif

static void
check_error(CUstream stream, CUresult error)
{
	CUstreamCaptureStatus status = CU_STREAM_CAPTURE_STATUS_ACTIVE;
	unsigned long long id = 0;

	CHECK_EQ(cuStreamGetId(stream, &id), error);
	CHECK_EQ(id, 0);
	CHECK_EQ(cuStreamIsCapturing(stream, &status), error);
	CHECK_EQ(status, CU_STREAM_CAPTURE_STATUS_ACTIVE);
}

static unsigned long long
stream_id(CUstream stream)
{
	CUstreamCaptureStatus status = CU_STREAM_CAPTURE_STATUS_INVALIDATED;
	unsigned long long id = 0;

	CHECK_EQ(cuStreamGetId(stream, &id), CUDA_SUCCESS);
	CHECK_EQ(cuStreamIsCapturing(stream, &status), CUDA_SUCCESS);
	CHECK_EQ(status, CU_STREAM_CAPTURE_STATUS_NONE);
	return (id);
}

int
main(void)
{
	CUcontext ctx, other;
	CUstream stream;
	unsigned long long first, second, implicit;

	check_error(NULL, CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	check_error(NULL, CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuStreamGetId(NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuStreamIsCapturing(NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	implicit = stream_id(NULL);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	first = stream_id(stream);
	CHECK(first != implicit);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK(stream_id(NULL) != implicit);
	CHECK_EQ(stream_id(stream), first);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(stream_id(NULL), implicit);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	check_error(stream, CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_NON_BLOCKING), CUDA_SUCCESS);
	second = stream_id(stream);
	CHECK(second != first && second != implicit);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK(stream_id(NULL) != implicit);
	implicit = stream_id(NULL);
	CHECK(implicit != first && implicit != second);
#ifdef CUDA_NATIVE_TESTING
	registry.last_stream_id = ULLONG_MAX;
	CHECK_EQ(stream_id(NULL), implicit);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuStreamGetId(stream, &first), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
#endif
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	return (t_done("Stream identity and capture state"));
}
