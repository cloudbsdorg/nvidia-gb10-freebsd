/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include "t.h"

enum { WIDTH = 7, HEIGHT = 5, DEPTH = 3, CHANNELS = 4, BAD_CHANNELS = 3 };

static void
check_bad(CUDA_ARRAY_DESCRIPTOR desc)
{
	CUarray array = NULL;
	CUDA_ARRAY_DESCRIPTOR bad = desc;

	CHECK_EQ(cuArrayCreate(NULL, &desc), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuArrayCreate(&array, NULL), CUDA_ERROR_INVALID_VALUE);
	bad.Width = 0;
	CHECK_EQ(cuArrayCreate(&array, &bad), CUDA_ERROR_INVALID_VALUE);
	bad = desc;
	bad.NumChannels = BAD_CHANNELS;
	CHECK_EQ(cuArrayCreate(&array, &bad), CUDA_ERROR_INVALID_VALUE);
	bad = desc;
	bad.Format = (CUarray_format)0;
	CHECK_EQ(cuArrayCreate(&array, &bad), CUDA_ERROR_INVALID_VALUE);
	bad = desc;
	bad.Width = SIZE_MAX;
	CHECK_EQ(cuArrayCreate(&array, &bad), CUDA_ERROR_INVALID_VALUE);
	CHECK(array == NULL);
	CHECK_EQ(cuArrayGetDescriptor(NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuArrayGetDescriptor(&bad, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuArrayDestroy(NULL), CUDA_ERROR_INVALID_HANDLE);
}

static void
check_volume(void)
{
	CUDA_ARRAY3D_DESCRIPTOR desc = {
		.Width = WIDTH, .Height = HEIGHT, .Depth = DEPTH,
		.Format = CU_AD_FORMAT_HALF, .NumChannels = CHANNELS
	};
	CUDA_ARRAY_DESCRIPTOR flat;
	CUarray array = NULL;

	CHECK_EQ(cuArray3DCreate(NULL, &desc), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuArray3DCreate(&array, NULL), CUDA_ERROR_INVALID_VALUE);
	desc.Flags = CUDA_ARRAY3D_LAYERED;
	CHECK_EQ(cuArray3DCreate(&array, &desc), CUDA_ERROR_NOT_SUPPORTED);
	desc.Flags = 0;
	desc.Depth = SIZE_MAX;
	CHECK_EQ(cuArray3DCreate(&array, &desc), CUDA_ERROR_INVALID_VALUE);
	desc.Depth = DEPTH;
	desc.Height = 0;
	CHECK_EQ(cuArray3DCreate(&array, &desc), CUDA_ERROR_INVALID_VALUE);
	desc.Height = HEIGHT;
	CHECK_EQ(cuArray3DCreate(&array, &desc), CUDA_SUCCESS);
	CHECK_EQ(cuArrayGetDescriptor(&flat, array), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuArrayDestroy(array), CUDA_SUCCESS);
}

int
main(void)
{
	CUDA_ARRAY_DESCRIPTOR desc = {
		.Width = WIDTH, .Height = HEIGHT,
		.Format = CU_AD_FORMAT_UNSIGNED_INT16, .NumChannels = CHANNELS
	}, got;
	CUcontext ctx, other;
	CUarray array = NULL;

	CHECK_EQ(cuArrayCreate(&array, &desc), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuArrayCreate(&array, &desc), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	check_bad(desc);
	check_volume();
	CHECK_EQ(cuArrayCreate(&array, &desc), CUDA_SUCCESS);
	CHECK_EQ(cuArrayGetDescriptor(&got, array), CUDA_SUCCESS);
	CHECK_EQ(got.Width, desc.Width);
	CHECK_EQ(got.Height, desc.Height);
	CHECK_EQ(got.Format, desc.Format);
	CHECK_EQ(got.NumChannels, desc.NumChannels);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuArrayGetDescriptor(&got, array), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuArrayDestroy(array), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuArrayDestroy(array), CUDA_SUCCESS);
	CHECK_EQ(cuArrayDestroy(array), CUDA_ERROR_INVALID_HANDLE);
	desc.Height = 0;
	desc.Format = CU_AD_FORMAT_FLOAT;
	CHECK_EQ(cuArrayCreate(&array, &desc), CUDA_SUCCESS);
	CHECK_EQ(cuArrayGetDescriptor(&got, array), CUDA_SUCCESS);
	CHECK_EQ(got.Height, 0);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuArrayGetDescriptor(&got, array), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("array storage and descriptors"));
}
