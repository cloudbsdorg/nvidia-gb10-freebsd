/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <limits.h>
#include "t.h"

enum { BASE_WIDTH = 9, LEVEL_COUNT = 4, PATTERN = 0x37 };

int
main(void)
{
	CUDA_ARRAY3D_DESCRIPTOR desc = {
		.Width = BASE_WIDTH, .Format = CU_AD_FORMAT_UNSIGNED_INT8,
		.NumChannels = 1
	};
	CUDA_ARRAY_DESCRIPTOR got;
	CUmipmappedArray mip = NULL;
	CUarray level = NULL;
	CUcontext ctx, other;
	unsigned char byte = PATTERN, readback = 0;

	CHECK_EQ(cuMipmappedArrayCreate(&mip, &desc, LEVEL_COUNT),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuMipmappedArrayCreate(&mip, &desc, LEVEL_COUNT),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMipmappedArrayCreate(NULL, &desc, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMipmappedArrayCreate(&mip, NULL, 1), CUDA_ERROR_INVALID_VALUE);
	desc.Width = 0;
	CHECK_EQ(cuMipmappedArrayCreate(&mip, &desc, 1), CUDA_ERROR_INVALID_VALUE);
	desc.Width = BASE_WIDTH;
	CHECK_EQ(cuMipmappedArrayCreate(&mip, &desc, UINT_MAX), CUDA_SUCCESS);
	CHECK_EQ(cuMipmappedArrayGetLevel(NULL, mip, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMipmappedArrayGetLevel(&level, mip, LEVEL_COUNT),
	    CUDA_ERROR_INVALID_VALUE);
	for (unsigned i = 0; i < LEVEL_COUNT; i++) {
		CHECK_EQ(cuMipmappedArrayGetLevel(&level, mip, i), CUDA_SUCCESS);
		CHECK_EQ(cuArrayGetDescriptor(&got, level), CUDA_SUCCESS);
		CHECK_EQ(got.Width, BASE_WIDTH >> i);
		CHECK_EQ(cuMemcpyHtoA(level, 0, &byte, sizeof(byte)), CUDA_SUCCESS);
		CHECK_EQ(cuMemcpyAtoH(&readback, level, 0, sizeof(byte)), CUDA_SUCCESS);
		CHECK_EQ(readback, PATTERN);
		CHECK_EQ(cuArrayDestroy(level), CUDA_ERROR_INVALID_HANDLE);
	}
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMipmappedArrayGetLevel(&level, mip, 0), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMipmappedArrayDestroy(mip), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuMipmappedArrayDestroy(mip), CUDA_SUCCESS);
	CHECK_EQ(cuArrayGetDescriptor(&got, level), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMipmappedArrayDestroy(mip), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMipmappedArrayCreate(&mip, &desc, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMipmappedArrayGetLevel(&level, mip, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMipmappedArrayGetLevel(&level, mip, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMipmappedArrayGetLevel(&level, mip, 0), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("mipmap level ownership"));
}
