/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Pitched device allocation, row addresses, padding and failure paths.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "stream_waiter.h"

/* Use an odd row width so stepping by the unpadded width loses alignment. */
enum { ROW_BYTES = 37, ROW_COUNT = 3, PADDING_SENTINEL = 0xa5 };
/* CUDA C++ Best Practices Guide, section 9.2.1, global-memory coalescing. */
enum { DEVICE_ACCESS_UNIT_BYTES = 32 };
enum { TEST_DEVICE };
enum { SLICE_COUNT = 2 };

static unsigned int allocation_calls;

static CUresult
no_pitch_memory(void *context, size_t bytes, void **object, uint64_t *address)
{
	(void)context;
	(void)bytes;
	(void)object;
	(void)address;
	allocation_calls++;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

static void
check_failures(void)
{
	struct CUctx_st *context = cuda_current_context();
	const cuda_provider *saved;
	cuda_provider provider;
	cuda_mem_ops memory;
	unsigned char marker;
	void *device = &marker;
	size_t pitch = ROW_BYTES;
	struct cudaPitchedPtr volume =
	    make_cudaPitchedPtr(&marker, ROW_BYTES, ROW_BYTES, ROW_COUNT);
	struct cudaExtent extent = make_cudaExtent(ROW_BYTES, ROW_COUNT, SLICE_COUNT);

	FAILS(cudaMallocPitch(NULL, &pitch, ROW_BYTES, ROW_COUNT),
	    cudaErrorInvalidValue);
	CHECK_EQ(pitch, ROW_BYTES);
	FAILS(cudaMallocPitch(&device, NULL, ROW_BYTES, ROW_COUNT),
	    cudaErrorInvalidValue);
	CHECK(device == &marker);
	CHECK(context != NULL);
	if (context == NULL)
		return;
	saved = context->device->provider;
	provider = *saved;
	memory = *saved->mem;
	memory.device_alloc = no_pitch_memory;
	provider.mem = &memory;
	context->device->provider = &provider;

	/* Reject pitch rounding and height multiplication overflow before
	 * entering the allocator. */
	FAILS(cudaMallocPitch(&device, &pitch, SIZE_MAX, 1),
	    cudaErrorInvalidValue);
	CHECK(device == &marker);
	CHECK_EQ(pitch, ROW_BYTES);
	FAILS(cudaMallocPitch(&device, &pitch, ROW_BYTES, SIZE_MAX),
	    cudaErrorInvalidValue);
	CHECK(device == &marker);
	CHECK_EQ(pitch, ROW_BYTES);
	CHECK_EQ(allocation_calls, 0);
	FAILS(cudaMallocPitch(&device, &pitch, ROW_BYTES, ROW_COUNT),
	    cudaErrorMemoryAllocation);
	CHECK(device == &marker);
	CHECK_EQ(pitch, ROW_BYTES);
	CHECK_EQ(allocation_calls, 1);

	FAILS(cudaMalloc3D(NULL, extent), cudaErrorInvalidValue);
	FAILS(cudaMalloc3D(&volume, make_cudaExtent(ROW_BYTES, SIZE_MAX,
	    SLICE_COUNT)), cudaErrorInvalidValue);
	FAILS(cudaMalloc3D(&volume, make_cudaExtent(SIZE_MAX, ROW_COUNT,
	    SLICE_COUNT)), cudaErrorInvalidValue);
	CHECK_EQ(allocation_calls, 1);
	FAILS(cudaMalloc3D(&volume, extent), cudaErrorMemoryAllocation);
	CHECK_EQ(allocation_calls, 2);
	CHECK(volume.ptr == &marker);
	CHECK_EQ(volume.pitch, ROW_BYTES);
	CHECK_EQ(volume.xsize, ROW_BYTES);
	CHECK_EQ(volume.ysize, ROW_COUNT);
	context->device->provider = saved;
}

static void
check_rows(void)
{
	unsigned char input[ROW_COUNT][ROW_BYTES];
	unsigned char output[ROW_COUNT][ROW_BYTES];
	void *device = NULL;
	size_t pitch = 0;
	cudaError_t status;

	for (size_t row = 0; row < ROW_COUNT; row++)
		for (size_t column = 0; column < ROW_BYTES; column++)
			input[row][column] = (unsigned char)(row * ROW_BYTES + column);
	memset(output, PADDING_SENTINEL, sizeof(output));

	status = cudaMallocPitch(&device, &pitch, ROW_BYTES, ROW_COUNT);
	CHECK_EQ(status, cudaSuccess);
	if (status != cudaSuccess)
		return;
	CHECK(device != NULL);
	CHECK(pitch >= ROW_BYTES && pitch <= SIZE_MAX / ROW_COUNT);
	CHECK_EQ((uintptr_t)device % DEVICE_ACCESS_UNIT_BYTES, 0);
	CHECK_EQ(pitch % DEVICE_ACCESS_UNIT_BYTES, 0);
	if (device != NULL && pitch >= ROW_BYTES && pitch <= SIZE_MAX / ROW_COUNT) {
		CHECK_EQ(cudaMemset(device, PADDING_SENTINEL, pitch * ROW_COUNT),
		    cudaSuccess);
		CHECK_EQ(cudaMemcpy2D(device, pitch, input, ROW_BYTES, ROW_BYTES,
		    ROW_COUNT, cudaMemcpyDefault), cudaSuccess);
		CHECK_EQ(cudaMemcpy2D(output, ROW_BYTES, device, pitch, ROW_BYTES,
		    ROW_COUNT, cudaMemcpyDefault), cudaSuccess);
		CHECK_EQ(memcmp(input, output, sizeof(input)), 0);
		if (pitch > ROW_BYTES) {
			for (size_t row = 0; row < ROW_COUNT; row++) {
				unsigned char observed = 0;
				const void *padding = (const void *)((uintptr_t)device +
				    row * pitch + ROW_BYTES);

				CHECK_EQ(cudaMemcpy(&observed, padding, sizeof(observed),
				    cudaMemcpyDefault), cudaSuccess);
				CHECK_EQ(observed, PADDING_SENTINEL);
			}
		}
	}
	CHECK_EQ(cudaFree(device), cudaSuccess);
}

static void
check_volume(void)
{
	struct cudaExtent extent = make_cudaExtent(ROW_BYTES, ROW_COUNT, SLICE_COUNT);
	struct cudaPitchedPtr volume = { 0 };
	unsigned char observed = 0;
	cudaError_t status = cudaMalloc3D(&volume, extent);

	CHECK_EQ(status, cudaSuccess);
	if (status != cudaSuccess)
		return;
	CHECK(volume.ptr != NULL);
	CHECK_EQ(volume.xsize, ROW_BYTES);
	CHECK_EQ(volume.ysize, ROW_COUNT);
	CHECK_EQ(volume.pitch % DEVICE_ACCESS_UNIT_BYTES, 0);
	CHECK(volume.pitch >= ROW_BYTES &&
	    volume.pitch <= SIZE_MAX / (ROW_COUNT * SLICE_COUNT));
	if (volume.ptr != NULL && volume.pitch >= ROW_BYTES &&
	    volume.pitch <= SIZE_MAX / (ROW_COUNT * SLICE_COUNT)) {
		size_t span = volume.pitch * ROW_COUNT * SLICE_COUNT;
		const void *last_byte = (const void *)((uintptr_t)volume.ptr +
		    span - 1);

		CHECK_EQ(cudaMemset(volume.ptr, PADDING_SENTINEL, span), cudaSuccess);
		CHECK_EQ(cudaMemcpy(&observed, last_byte, sizeof(observed),
		    cudaMemcpyDeviceToHost), cudaSuccess);
		CHECK_EQ(observed, PADDING_SENTINEL);
	}
	CHECK_EQ(cudaFree(volume.ptr), cudaSuccess);

	extent.depth = 0;
	CHECK_EQ(cudaMalloc3D(&volume, extent), cudaSuccess);
	CHECK(volume.ptr == NULL);
	CHECK_EQ(volume.xsize, ROW_BYTES);
	CHECK_EQ(volume.ysize, ROW_COUNT);
}

static int
check_startup_failure(cudaError_t expected, const char *name)
{
	unsigned char marker;
	void *device = &marker;
	size_t pitch = ROW_BYTES;
	struct cudaPitchedPtr volume =
	    make_cudaPitchedPtr(&marker, ROW_BYTES, ROW_BYTES, ROW_COUNT);
	struct cudaExtent extent = make_cudaExtent(ROW_BYTES, ROW_COUNT, SLICE_COUNT);

	FAILS(cudaMallocPitch(&device, &pitch, ROW_BYTES, ROW_COUNT), expected);
	CHECK(device == &marker);
	CHECK_EQ(pitch, ROW_BYTES);
	FAILS(cudaMalloc3D(&volume, extent), expected);
	CHECK(volume.ptr == &marker);
	CHECK_EQ(volume.pitch, ROW_BYTES);
	CHECK_EQ(volume.xsize, ROW_BYTES);
	CHECK_EQ(volume.ysize, ROW_COUNT);
	return (t_done(name));
}

int
main(int argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "no-device") == 0)
		return (check_startup_failure(cudaErrorNoDevice,
		    "pitched allocation without a visible device"));
	if (argc == 2 && strcmp(argv[1], "driver-down") == 0)
		return (check_startup_failure(cudaErrorNotSupported,
		    "pitched allocation with an unavailable provider"));

	CHECK_EQ(cudaSetDevice(TEST_DEVICE), cudaSuccess);
	check_rows();
	check_volume();
	check_failures();
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("pitched allocation"));
}
