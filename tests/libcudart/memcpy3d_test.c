/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Pitched volumes with different row and slice strides.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "stream_waiter.h"
#include "cudart_driver.h"

enum {
	HOST_PITCH = 7,
	HOST_ROWS = 4,
	DEVICE_WIDTH = 11,
	WIDE_DEVICE_WIDTH = 65,
	DEVICE_ROWS = 5,
	VOLUME_SLICES = 3,
	REGION_WIDTH = 3,
	REGION_ROWS = 2,
	REGION_SLICES = 2,
	START_COLUMN = 1,
	START_ROW = 1,
	START_SLICE = 1,
	PADDING = 0xa5,
	INVALID_COPY_KIND = -1,
	COPY_DEVICE = 0,
	OTHER_DEVICE = 1
};

static cudaMemcpy3DParms
host_volume(void *dst, void *src)
{
	cudaMemcpy3DParms copy = {
		.srcPos = { .x = START_COLUMN, .y = START_ROW, .z = START_SLICE },
		.srcPtr = { .ptr = src, .pitch = HOST_PITCH,
		    .xsize = HOST_PITCH, .ysize = HOST_ROWS },
		.dstPos = { .x = START_COLUMN, .y = START_ROW, .z = START_SLICE },
		.dstPtr = { .ptr = dst, .pitch = HOST_PITCH,
		    .xsize = HOST_PITCH, .ysize = HOST_ROWS },
		.extent = { .width = REGION_WIDTH, .height = REGION_ROWS,
		    .depth = REGION_SLICES },
		.kind = cudaMemcpyHostToHost
	};

	return (copy);
}

static void
check_volume(void)
{
	unsigned char input[VOLUME_SLICES][HOST_ROWS][HOST_PITCH];
	unsigned char output[VOLUME_SLICES][HOST_ROWS][HOST_PITCH];
	unsigned char expected[VOLUME_SLICES][HOST_ROWS][HOST_PITCH];
	cudaMemcpy3DParms copy;
	cudaPitchedPtr device = {
		.xsize = DEVICE_WIDTH,
		.ysize = DEVICE_ROWS
	};
	cudaError_t status;

	for (size_t z = 0; z < VOLUME_SLICES; z++)
		for (size_t y = 0; y < HOST_ROWS; y++)
			for (size_t x = 0; x < HOST_PITCH; x++)
				input[z][y][x] = (unsigned char)
				    ((z * HOST_ROWS + y) * HOST_PITCH + x);
	memset(expected, PADDING, sizeof(expected));
	for (size_t z = START_SLICE; z < START_SLICE + REGION_SLICES; z++)
		for (size_t y = START_ROW; y < START_ROW + REGION_ROWS; y++)
			memcpy(&expected[z][y][START_COLUMN],
			    &input[z][y][START_COLUMN], REGION_WIDTH);

	copy = host_volume(output, input);
	copy.kind = cudaMemcpyDefault;
	memset(output, PADDING, sizeof(output));
	CHECK_EQ(cudaMemcpy3D(&copy), cudaSuccess);
	CHECK_EQ(memcmp(output, expected, sizeof(output)), 0);

	status = cudaMallocPitch(&device.ptr, &device.pitch, DEVICE_WIDTH,
	    DEVICE_ROWS * VOLUME_SLICES);
	CHECK_EQ(status, cudaSuccess);
	if (status != cudaSuccess)
		return;
	copy.kind = cudaMemcpyHostToDevice;
	copy.dstPtr = device;
	CHECK_EQ(cudaMemcpy3D(&copy), cudaSuccess);
	copy = host_volume(output, input);
	copy.srcPtr = device;
	copy.kind = cudaMemcpyDefault;
	memset(output, PADDING, sizeof(output));
	CHECK_EQ(cudaMemcpy3D(&copy), cudaSuccess);
	CHECK_EQ(memcmp(output, expected, sizeof(output)), 0);

	copy.srcPos.z = VOLUME_SLICES;
	FAILS(cudaMemcpy3D(&copy), cudaErrorInvalidValue);
	copy.srcPos.z = START_SLICE;
	copy.kind = cudaMemcpyHostToHost;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorInvalidMemcpyDirection,
	    "cudaMemcpyDeviceToHost or cudaMemcpyDefault");
	CHECK_EQ(cudaFree(device.ptr), cudaSuccess);
}

static void
check_device_copy(void)
{
	unsigned char input[VOLUME_SLICES][HOST_ROWS][HOST_PITCH];
	unsigned char output[VOLUME_SLICES][HOST_ROWS][HOST_PITCH];
	unsigned char expected[VOLUME_SLICES][HOST_ROWS][HOST_PITCH];
	cudaMemcpy3DParms whole = host_volume(output, input);
	cudaMemcpy3DParms region = whole;
	cudaPitchedPtr host_output = whole.dstPtr;
	cudaPitchedPtr src = { .xsize = DEVICE_WIDTH, .ysize = HOST_ROWS };
	cudaPitchedPtr dst = { .xsize = WIDE_DEVICE_WIDTH, .ysize = HOST_ROWS };
	cudaError_t status;

	status = cudaMallocPitch(&src.ptr, &src.pitch, src.xsize,
	    HOST_ROWS * VOLUME_SLICES);
	CHECK_EQ(status, cudaSuccess);
	if (status != cudaSuccess)
		return;
	status = cudaMallocPitch(&dst.ptr, &dst.pitch, dst.xsize,
	    HOST_ROWS * VOLUME_SLICES);
	CHECK_EQ(status, cudaSuccess);
	if (status != cudaSuccess) {
		CHECK_EQ(cudaFree(src.ptr), cudaSuccess);
		return;
	}
	CHECK(src.pitch != dst.pitch);
	for (size_t z = 0; z < VOLUME_SLICES; z++)
		for (size_t y = 0; y < HOST_ROWS; y++)
			for (size_t x = 0; x < HOST_PITCH; x++)
				input[z][y][x] = (unsigned char)
				    ((z * HOST_ROWS + y) * HOST_PITCH + x);
	memset(output, PADDING, sizeof(output));
	memset(expected, PADDING, sizeof(expected));
	for (size_t z = 0; z < REGION_SLICES; z++)
		for (size_t y = 0; y < REGION_ROWS; y++)
			memcpy(expected[z][y],
			    &input[z + START_SLICE][y + START_ROW][START_COLUMN],
			    REGION_WIDTH);

	whole.srcPos = (cudaPos){ 0 };
	whole.dstPos = (cudaPos){ 0 };
	whole.extent = (cudaExtent){ .width = HOST_PITCH, .height = HOST_ROWS,
	    .depth = VOLUME_SLICES };
	whole.dstPtr = src;
	whole.kind = cudaMemcpyHostToDevice;
	CHECK_EQ(cudaMemcpy3D(&whole), cudaSuccess);
	whole.srcPtr = host_output;
	whole.dstPtr = dst;
	CHECK_EQ(cudaMemcpy3D(&whole), cudaSuccess);

	region.srcPtr = src;
	region.dstPtr = dst;
	region.dstPos = (cudaPos){ 0 };
	region.kind = cudaMemcpyDeviceToDevice;
	CHECK_EQ(cudaMemcpy3D(&region), cudaSuccess);
	whole.srcPtr = dst;
	whole.dstPtr = host_output;
	whole.kind = cudaMemcpyDeviceToHost;
	CHECK_EQ(cudaMemcpy3D(&whole), cudaSuccess);
	CHECK_EQ(memcmp(output, expected, sizeof(output)), 0);
	CHECK_EQ(cudaFree(dst.ptr), cudaSuccess);
	CHECK_EQ(cudaFree(src.ptr), cudaSuccess);
}

static void
check_invalid_volumes(void)
{
	unsigned char input[VOLUME_SLICES][HOST_ROWS][HOST_PITCH] = { 0 };
	unsigned char output[VOLUME_SLICES][HOST_ROWS][HOST_PITCH];
	unsigned char expected[sizeof(output)];
	const cudaMemcpy3DParms original = host_volume(output, input);
	cudaMemcpy3DParms copy = original;

	memset(output, PADDING, sizeof(output));
	memset(expected, PADDING, sizeof(expected));
	FAILS(cudaMemcpy3D(NULL), cudaErrorInvalidValue);
	copy.kind = (cudaMemcpyKind)INVALID_COPY_KIND;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorInvalidMemcpyDirection,
	    "cudaMemcpyDeviceToDevice or cudaMemcpyDefault");
	copy = original;
	copy.srcPtr.ptr = NULL;
	FAILS(cudaMemcpy3D(&copy), cudaErrorInvalidValue);
	copy.srcArray = (cudaArray_t)(void *)input;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorNotSupported, "pitched linear");
	copy.srcPtr = original.srcPtr;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorInvalidValue, "srcArray");
	copy = original;
	copy.dstPtr.pitch = REGION_WIDTH;
	FAILS(cudaMemcpy3D(&copy), cudaErrorInvalidPitchValue);
	copy = original;
	copy.dstPtr.xsize = REGION_WIDTH;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorInvalidValue,
	    "destination region exceeds xsize");
	copy = original;
	copy.srcPtr.ysize = REGION_ROWS;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorInvalidValue,
	    "source region exceeds ysize");
	copy = original;
	copy.srcPtr.xsize = HOST_PITCH + 1;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorInvalidPitchValue,
	    "source xsize exceeds pitch");
	copy = original;
	copy.dstPos.z = SIZE_MAX;
	FAILS(cudaMemcpy3D(&copy), cudaErrorInvalidValue);
	copy = original;
	copy.dstPtr.pitch = SIZE_MAX;
	FAILS(cudaMemcpy3D(&copy), cudaErrorInvalidValue);
	copy = original;
	copy.extent.depth = 0;
	CHECK_EQ(cudaMemcpy3D(&copy), cudaSuccess);
	CHECK_EQ(memcmp(output, expected, sizeof(output)), 0);
}

static void
check_other_device(void)
{
	unsigned char input[VOLUME_SLICES][HOST_ROWS][HOST_PITCH] = { 0 };
	unsigned char output[sizeof(input)];
	cudaMemcpy3DParms copy = host_volume(output, input);
	cudaPitchedPtr other = { .xsize = HOST_PITCH, .ysize = HOST_ROWS };

	CHECK_EQ(cudaSetDevice(OTHER_DEVICE), cudaSuccess);
	cudaError_t status = cudaMallocPitch(&other.ptr, &other.pitch,
	    HOST_PITCH, HOST_ROWS * VOLUME_SLICES);
	CHECK_EQ(status, cudaSuccess);
	if (status != cudaSuccess)
		return;
	CHECK_EQ(cudaSetDevice(COPY_DEVICE), cudaSuccess);
	copy.dstPtr = other;
	copy.kind = cudaMemcpyHostToDevice;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorNotSupported, "cross-device");
	copy = host_volume(output, input);
	copy.srcPtr = other;
	copy.kind = cudaMemcpyDefault;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorNotSupported, "cross-device");
	CHECK_EQ(cudaSetDevice(OTHER_DEVICE), cudaSuccess);
	CHECK_EQ(cudaFree(other.ptr), cudaSuccess);
}

static void
check_unavailable_copy(void)
{
	unsigned char input[VOLUME_SLICES][HOST_ROWS][HOST_PITCH] = { 0 };
	unsigned char output[sizeof(input)];
	cudaMemcpy3DParms copy = host_volume(output, input);
	__typeof__(cuMemcpy3DAsync) *saved = cudart_driver_api.cuMemcpy3DAsync;

	cudart_driver_api.cuMemcpy3DAsync = NULL;
	FAILS_REASON(cudaMemcpy3D(&copy), cudaErrorNotSupported,
	    "cuMemcpy3DAsync is unavailable. Copy each slice with cudaMemcpy2D");
	cudart_driver_api.cuMemcpy3DAsync = saved;
}

static CUDA_MEMCPY3D pending_copy;
static bool copy_pending;
static CUresult completion_result;

static CUresult
defer_volume_copy(const CUDA_MEMCPY3D *p, CUstream stream)
{
	CHECK(stream == NULL);
	CHECK(!copy_pending);
	pending_copy = *p;
	copy_pending = true;
	return (CUDA_SUCCESS);
}

static CUresult
complete_volume_copy(CUstream stream)
{
	CHECK(copy_pending);
	copy_pending = false;
	if (completion_result != CUDA_SUCCESS)
		return (completion_result);
	return (cuMemcpy3DAsync(&pending_copy, stream));
}

static void
check_completion(void)
{
	unsigned char input[VOLUME_SLICES][HOST_ROWS][HOST_PITCH] = { 0 };
	unsigned char output[VOLUME_SLICES][HOST_ROWS][HOST_PITCH];
	cudaMemcpy3DParms copy = host_volume(output, input);
	struct cudart_driver_table saved = cudart_driver_api;

	cudart_driver_api.cuMemcpy3DAsync = defer_volume_copy;
	cudart_driver_api.cuStreamSynchronize = complete_volume_copy;
	memset(output, PADDING, sizeof(output));
	completion_result = CUDA_SUCCESS;
	CHECK_EQ(cudaMemcpy3D(&copy), cudaSuccess);
	CHECK(!copy_pending);
	CHECK_EQ(output[START_SLICE][START_ROW][START_COLUMN], 0);
	copy_pending = false;
	completion_result = CUDA_ERROR_INVALID_VALUE;
	FAILS(cudaMemcpy3D(&copy), cudaErrorInvalidValue);
	CHECK(!copy_pending);
	copy_pending = false;
	cudart_driver_api = saved;
}

int
main(int argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "other-device") == 0) {
		check_other_device();
		return (t_done("Runtime pitched 3D copy across devices"));
	}
	if (argc == 2) {
		unsigned char input[VOLUME_SLICES][HOST_ROWS][HOST_PITCH] = { 0 };
		unsigned char output[sizeof(input)];
		cudaMemcpy3DParms copy = host_volume(output, input);
		cudaError_t expected = strcmp(argv[1], "no-device") == 0 ?
		    cudaErrorNoDevice : cudaErrorNotSupported;

		memset(output, PADDING, sizeof(output));
		FAILS(cudaMemcpy3D(&copy), expected);
		copy.extent.depth = 0;
		CHECK_EQ(cudaMemcpy3D(&copy), cudaSuccess);
		CHECK_EQ(output[0], PADDING);
		return (t_done("Runtime pitched 3D copy startup failure"));
	}
	check_volume();
	check_device_copy();
	check_unavailable_copy();
	check_completion();
	check_invalid_volumes();
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("Runtime pitched 3D copies"));
}
