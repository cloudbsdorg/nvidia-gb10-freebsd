/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include "cuda_mem_internal.h"
#include "t.h"

enum { PITCH = 8, ROWS = 3, DEPTH = 2, WIDTH = 4,
    TOTAL = PITCH * ROWS * DEPTH, X = 1, Y = 1, PAD = 0xa5 };

static void
check_errors(CUDA_MEMCPY3D_PEER c, CUstream stream)
{
	CUDA_MEMCPY3D_PEER bad = c;

	CHECK_EQ(cuMemcpy3DPeerAsync(NULL, stream), CUDA_ERROR_INVALID_VALUE);
	bad.srcContext = NULL;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_CONTEXT);
	bad = c;
	bad.dstLOD = 1;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_VALUE);
	bad = c;
	bad.srcMemoryType = CU_MEMORYTYPE_ARRAY;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_NOT_SUPPORTED);
	bad = c;
	bad.dstMemoryType = (CUmemorytype)0;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_VALUE);
	bad = c;
	bad.srcPitch = WIDTH;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_VALUE);
	bad = c;
	bad.dstZ = SIZE_MAX;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_VALUE);
	bad = c;
	bad.srcHeight = 0;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_VALUE);
	bad = c;
	bad.dstDevice += PITCH;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_VALUE);
	bad = c;
	bad.srcDevice += TOTAL;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_VALUE);
	bad = c;
	bad.dstDevice = 0;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_ERROR_INVALID_VALUE);
	bad = c;
	bad.WidthInBytes = 0;
	CHECK_EQ(cuMemcpy3DPeerAsync(&bad, stream), CUDA_SUCCESS);
	cuda_test_copy_oom();
	CHECK_EQ(cuMemcpy3DPeerAsync(&c, stream), CUDA_ERROR_OUT_OF_MEMORY);
}

int
main(void)
{
	CUDA_MEMCPY3D_PEER c = {
		.srcMemoryType = CU_MEMORYTYPE_DEVICE,
		.dstMemoryType = CU_MEMORYTYPE_DEVICE,
		.srcPitch = PITCH, .dstPitch = PITCH,
		.srcHeight = ROWS, .dstHeight = ROWS,
		.srcXInBytes = X, .dstY = Y,
		.WidthInBytes = WIDTH, .Height = ROWS - Y, .Depth = DEPTH
	};
	unsigned char input[TOTAL], output[TOTAL], expected[TOTAL];
	CUstream stream;
	CUcontext current;

	CHECK_EQ(cuMemcpy3DPeerAsync(&c, NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy3DPeerAsync(&c, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&c.srcContext, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&c.srcDevice, TOTAL), CUDA_SUCCESS);
	for (size_t i = 0; i < TOTAL; i++)
		input[i] = (unsigned char)i;
	CHECK_EQ(cuMemcpyHtoD(c.srcDevice, input, TOTAL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&c.dstContext, CU_CTX_SCHED_AUTO, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&c.dstDevice, TOTAL), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8(c.dstDevice, PAD, TOTAL), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	check_errors(c, stream);
	memset(expected, PAD, TOTAL);
	CHECK_EQ(cuMemcpyDtoH(output, c.dstDevice, TOTAL), CUDA_SUCCESS);
	CHECK_EQ(memcmp(output, expected, TOTAL), 0);
	CHECK_EQ(cuMemcpy3DPeerAsync(&c, stream), CUDA_SUCCESS);
	for (size_t i = 0; i < ROWS * DEPTH; i++)
		if (i % ROWS >= Y)
			memcpy(expected + i * PITCH, input + (i - Y) * PITCH + X,
			    WIDTH);
	CHECK_EQ(cuMemcpyDtoH(output, c.dstDevice, TOTAL), CUDA_SUCCESS);
	CHECK_EQ(memcmp(output, expected, TOTAL), 0);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == c.dstContext);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy3DPeerAsync(&c, stream), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(c.dstContext), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy3DPeerAsync(&c, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(c.srcContext), CUDA_SUCCESS);
	return (t_done("pitched peer volume"));
}
