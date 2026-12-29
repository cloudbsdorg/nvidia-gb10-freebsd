/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include <string.h>
#include "t.h"

/* No public memory kind uses zero. */
#define INVALID_MEMORY_TYPE ((CUmemorytype)0)
/* Two padded planes with a one-byte horizontal source offset. */
enum { PITCH = 8, ROWS = 3, PLANES = 2, WIDTH = 4, OFFSET = 1,
    SIZE = PITCH * ROWS * PLANES, LAST = SIZE - 1 };

static void
check_layouts(CUdeviceptr d, CUstream stream)
{
	unsigned char bytes[SIZE] = {0}, copy[SIZE] = {0};
	CUdeviceptr other = 0;
	CUcontext owner = NULL, foreign = NULL;
	CUDA_MEMCPY3D v = {
		.srcMemoryType = CU_MEMORYTYPE_HOST, .srcHost = bytes,
		.srcPitch = PITCH, .srcHeight = ROWS,
		.dstMemoryType = CU_MEMORYTYPE_HOST, .dstHost = copy,
		.dstPitch = PITCH, .dstHeight = ROWS,
		.WidthInBytes = WIDTH, .Height = 1, .Depth = 1
	};

	bytes[LAST] = WIDTH;
	v.srcXInBytes = PITCH - WIDTH;
	v.srcY = ROWS - 1;
	v.srcZ = PLANES - 1;
	CHECK_EQ(cuMemcpy3DAsync(&v, NULL), CUDA_SUCCESS);
	CHECK_EQ(copy[WIDTH - 1], WIDTH);
	CHECK_EQ(cuMemHostRegister(bytes, SIZE, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostRegister(copy, SIZE, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_SUCCESS);
	v.dstHost = copy + LAST;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_ERROR_INVALID_VALUE);
	v.dstHost = copy;
	CHECK_EQ(cuMemHostUnregister(bytes), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(copy), CUDA_SUCCESS);
	v.dstXInBytes = PITCH;
	CHECK_EQ(cuMemcpy3DAsync(&v, NULL), CUDA_ERROR_INVALID_VALUE);
	v.dstXInBytes = 0;
	v.srcZ = v.srcY = v.srcXInBytes = 0;
	v.srcHost = NULL;
	CHECK_EQ(cuMemcpy3DAsync(&v, NULL), CUDA_ERROR_INVALID_VALUE);
	v.srcMemoryType = CU_MEMORYTYPE_UNIFIED;
	v.srcDevice = d;
	v.dstMemoryType = CU_MEMORYTYPE_DEVICE;
	CHECK_EQ(cuMemAlloc(&other, SIZE), CUDA_SUCCESS);
	v.dstDevice = other;
	v.srcHeight = 1;
	v.srcY = 1;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_ERROR_INVALID_VALUE);
	v.srcY = 0;
	v.srcHeight = ROWS;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(copy, other, WIDTH), CUDA_SUCCESS);
	CHECK_EQ(copy[0], 1 + OFFSET);
	v.dstDevice = 0;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_ERROR_INVALID_VALUE);
	v.dstDevice = other;
	v.dstMemoryType = INVALID_MEMORY_TYPE;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_ERROR_INVALID_VALUE);
	v.dstMemoryType = CU_MEMORYTYPE_DEVICE;
	v.reserved1 = copy;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_ERROR_INVALID_VALUE);
	v.reserved1 = NULL;
	v.Depth = 0;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_SUCCESS);
	v.Depth = PLANES;
	v.srcPitch = SIZE_MAX;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_ERROR_INVALID_VALUE);
	v.srcPitch = PITCH;
	v.srcY = SIZE_MAX;
	v.Height = ROWS;
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_ERROR_INVALID_VALUE);
	v.srcY = 0;
	CHECK_EQ(cuCtxGetCurrent(&owner), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&foreign, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(foreign), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy3DAsync(&v, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(owner), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(foreign), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(other), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy3DAsync(&v, stream), CUDA_ERROR_INVALID_VALUE);
}

static void
check_allocation(void)
{
	enum { WORD = 4, DOUBLE_WORD = 8, VECTOR = 16, INVALID_ELEMENT = 3 };
	const unsigned elements[] = { WORD, DOUBLE_WORD, VECTOR };
	CUdeviceptr device = 0;
	size_t pitch = 0, bytes = 0;
	unsigned char input[SIZE] = {0}, output[SIZE] = {0};
	CUDA_MEMCPY2D copy = {
		.srcMemoryType = CU_MEMORYTYPE_HOST, .srcHost = input,
		.srcPitch = PITCH, .dstMemoryType = CU_MEMORYTYPE_DEVICE,
		.WidthInBytes = WIDTH, .Height = ROWS
	};

	CHECK_EQ(cuMemAllocPitch(NULL, &pitch, WIDTH, ROWS, WORD),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAllocPitch(&device, NULL, WIDTH, ROWS, WORD),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAllocPitch(&device, &pitch, 0, ROWS, WORD),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAllocPitch(&device, &pitch, WIDTH, 0, WORD),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAllocPitch(&device, &pitch, WIDTH, ROWS, INVALID_ELEMENT),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAllocPitch(&device, &pitch, SIZE_MAX, ROWS, WORD),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAllocPitch(&device, &pitch, WIDTH, SIZE_MAX, WORD),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAllocPitch(&device, &pitch, SIZE_MAX / ROWS, 1, WORD),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(device, 0);
	CHECK_EQ(pitch, 0);
	for (size_t i = 0; i < sizeof(elements) / sizeof(*elements); i++) {
		CHECK_EQ(cuMemAllocPitch(&device, &pitch, WIDTH + OFFSET, ROWS,
		    elements[i]), CUDA_SUCCESS);
		CHECK(pitch >= WIDTH + OFFSET);
		CHECK_EQ(pitch % elements[i], 0);
		CHECK_EQ(cuMemGetAddressRange(NULL, &bytes, device), CUDA_SUCCESS);
		CHECK_EQ(bytes, pitch * ROWS);
		copy.dstDevice = device;
		copy.dstPitch = pitch;
		input[PITCH * (ROWS - 1)] = elements[i];
		CHECK_EQ(cuMemcpy2D(&copy), CUDA_SUCCESS);
		CHECK_EQ(cuMemcpyDtoH(output, device + pitch * (ROWS - 1), WIDTH),
		    CUDA_SUCCESS);
		CHECK_EQ(output[0], elements[i]);
		CHECK_EQ(cuMemFree(device), CUDA_SUCCESS);
	}
}

int
main(void)
{
	unsigned char input[SIZE], output[SIZE] = {0};
	CUdeviceptr d = 0;
	CUcontext ctx = NULL;
	CUstream stream = NULL;
	CUDA_MEMCPY2D flat = {
		.srcMemoryType = CU_MEMORYTYPE_HOST, .srcHost = input,
		.srcPitch = PITCH, .srcXInBytes = OFFSET,
		.dstMemoryType = CU_MEMORYTYPE_DEVICE, .dstPitch = PITCH,
		.WidthInBytes = WIDTH, .Height = ROWS
	};
	CUDA_MEMCPY3D volume = {
		.srcMemoryType = CU_MEMORYTYPE_DEVICE, .srcPitch = PITCH,
		.srcHeight = ROWS, .dstMemoryType = CU_MEMORYTYPE_HOST,
		.dstHost = output, .dstPitch = PITCH, .dstHeight = ROWS,
		.WidthInBytes = WIDTH, .Height = ROWS, .Depth = PLANES
	};

	for (size_t i = 0; i < SIZE; i++)
		input[i] = i + 1;
	CHECK_EQ(cuMemcpy2D(&flat), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuMemcpy2DUnaligned(&flat), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuMemcpy3D(&volume), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuMemcpy2DAsync(&flat, NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuMemcpy3DAsync(&volume, NULL), CUDA_ERROR_NOT_INITIALIZED);
	size_t pitch = 0;
	CHECK_EQ(cuMemAllocPitch(&d, &pitch, WIDTH, ROWS, sizeof(uint32_t)),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAllocPitch(&d, &pitch, WIDTH, ROWS, sizeof(uint32_t)),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpy2D(&flat), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpy2DUnaligned(&flat), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpy3D(&volume), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpy2DAsync(&flat, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpy3DAsync(&volume, NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_NON_BLOCKING), CUDA_SUCCESS);
	check_allocation();
	CHECK_EQ(cuMemAlloc(&d, SIZE), CUDA_SUCCESS);
	flat.dstDevice = volume.srcDevice = d;
	CHECK_EQ(cuMemcpy2D(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy2DUnaligned(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy3D(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy2D(&flat), CUDA_SUCCESS);
	flat.dstDevice += PITCH * ROWS;
	flat.srcHost = input + PITCH * ROWS;
	CHECK_EQ(cuMemcpy2DUnaligned(&flat), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy3D(&volume), CUDA_SUCCESS);
	for (size_t i = 0; i < SIZE; i++)
		CHECK_EQ(output[i], i % PITCH < WIDTH ? input[i + OFFSET] : 0);
	memset(output, 0, sizeof(output));
	CHECK_EQ(cuMemsetD8(d, 0, SIZE), CUDA_SUCCESS);
	flat.dstDevice = d;
	flat.srcHost = input;
	CHECK_EQ(cuMemcpy2DAsync(NULL, stream), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy3DAsync(NULL, stream), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy2DAsync(&flat, stream), CUDA_SUCCESS);
	flat.dstDevice += PITCH * ROWS;
	flat.srcHost = input + PITCH * ROWS;
	CHECK_EQ(cuMemcpy2DAsync(&flat, stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy3DAsync(&volume, stream), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(stream), CUDA_SUCCESS);
	for (size_t i = 0; i < SIZE; i++)
		CHECK_EQ(output[i], i % PITCH < WIDTH ? input[i + OFFSET] : 0);
	check_layouts(d, stream);
	flat.srcPitch = WIDTH;
	CHECK_EQ(cuMemcpy2D(&flat), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy2DUnaligned(&flat), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy2DAsync(&flat, stream), CUDA_ERROR_INVALID_VALUE);
	flat.srcPitch = PITCH;
	flat.dstDevice = d + LAST;
	CHECK_EQ(cuMemcpy2DAsync(&flat, stream), CUDA_ERROR_INVALID_VALUE);
	volume.srcHeight = ROWS - 1;
	CHECK_EQ(cuMemcpy3DAsync(&volume, stream), CUDA_ERROR_INVALID_VALUE);
	volume.srcHeight = ROWS;
	volume.srcZ = SIZE_MAX;
	CHECK_EQ(cuMemcpy3D(&volume), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpy3DAsync(&volume, stream), CUDA_ERROR_INVALID_VALUE);
	volume.srcZ = 0;
	volume.srcLOD = 1;
	CHECK_EQ(cuMemcpy3DAsync(&volume, stream), CUDA_ERROR_INVALID_VALUE);
	volume.srcLOD = 0;
	volume.srcMemoryType = CU_MEMORYTYPE_ARRAY;
	CHECK_EQ(cuMemcpy3D(&volume), CUDA_ERROR_NOT_SUPPORTED);
	flat.srcMemoryType = CU_MEMORYTYPE_ARRAY;
	CHECK_EQ(cuMemcpy2D(&flat), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemcpy2DUnaligned(&flat), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemcpy3DAsync(&volume, stream), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpy2DAsync(&flat, stream), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemcpy3DAsync(&volume, stream), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("pitched copies"));
}
