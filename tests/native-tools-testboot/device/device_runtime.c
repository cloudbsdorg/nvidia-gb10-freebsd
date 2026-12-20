/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdio.h>
#include <string.h>
#include <cuda.h>
#include <cuda_runtime_api.h>

#define CHECK(call) do { \
	cudaError_t error = (call); \
	printf("%s: %s\n", #call, cudaGetErrorString(error)); \
	if (error != cudaSuccess) return (1); \
} while (0)

static int
check_host_allocation(void)
{
	enum { HOST_SAMPLE = 0xa5, HOST_SAMPLE_UPDATED = 0x5a };
	const unsigned int flags[] = { cudaHostAllocDefault, cudaHostAllocMapped };
	struct cudaPointerAttributes attrs;
	unsigned char sample = HOST_SAMPLE;
	void *device;
	void *host;

	CHECK(cudaMalloc(&device, sizeof(sample)));
	for (size_t i = 0; i < sizeof(flags) / sizeof(flags[0]); i++) {
		host = NULL;
		CHECK(cudaHostAlloc(&host, sizeof(sample), flags[i]));
		CHECK(cudaPointerGetAttributes(&attrs, host));
		if (attrs.type != cudaMemoryTypeHost || attrs.hostPointer != host ||
		    attrs.devicePointer == NULL)
			return (1);
		CHECK(cudaMemcpy(device, &sample, sizeof(sample), cudaMemcpyHostToDevice));
		CHECK(cudaMemcpy(host, device, sizeof(sample), cudaMemcpyDeviceToHost));
		if (*(unsigned char *)host != sample)
			return (1);
		if (flags[i] == cudaHostAllocMapped) {
			void *alias = NULL;

			CHECK(cudaHostGetDevicePointer(&alias, host, 0));
			if (alias != attrs.devicePointer ||
			    cuMemsetD8((CUdeviceptr)(uintptr_t)alias, HOST_SAMPLE_UPDATED,
			    sizeof(sample)) != CUDA_SUCCESS ||
			    *(unsigned char *)host != HOST_SAMPLE_UPDATED)
				return (1);
		}
		CHECK(cudaFreeHost(host));
	}
	CHECK(cudaFree(device));
	return (0);
}

static int
check_pitched_volume(void)
{
	enum { ROW_BYTES = 17, WIDE_ROW_BYTES = 35, ROWS_PER_SLICE = 3,
	    SLICES = 2 };
	unsigned char input[SLICES][ROWS_PER_SLICE][ROW_BYTES];
	unsigned char output[SLICES][ROWS_PER_SLICE][ROW_BYTES] = { 0 };
	struct cudaMemcpy3DParms copy = {
		.srcPtr = { .ptr = input, .pitch = ROW_BYTES,
		    .xsize = ROW_BYTES, .ysize = ROWS_PER_SLICE },
		.dstPtr = { .xsize = ROW_BYTES, .ysize = ROWS_PER_SLICE },
		.extent = { .width = ROW_BYTES, .height = ROWS_PER_SLICE, .depth = SLICES },
		.kind = cudaMemcpyHostToDevice
	};
	struct cudaPitchedPtr host = copy.srcPtr;
	struct cudaPitchedPtr wider = { .xsize = WIDE_ROW_BYTES,
	    .ysize = ROWS_PER_SLICE };

	for (size_t z = 0; z < SLICES; z++)
		for (size_t y = 0; y < ROWS_PER_SLICE; y++)
			for (size_t x = 0; x < ROW_BYTES; x++)
				input[z][y][x] = (unsigned char)
				    ((z * ROWS_PER_SLICE + y) * ROW_BYTES + x);
	CHECK(cudaMallocPitch(&copy.dstPtr.ptr, &copy.dstPtr.pitch,
	    ROW_BYTES, ROWS_PER_SLICE * SLICES));
	CHECK(cudaMemcpy3D(&copy));
	copy.srcPtr = copy.dstPtr;
	CHECK(cudaMallocPitch(&wider.ptr, &wider.pitch, wider.xsize,
	    ROWS_PER_SLICE * SLICES));
	copy.dstPtr = wider;
	copy.kind = cudaMemcpyDeviceToDevice;
	CHECK(cudaMemcpy3D(&copy));
	CHECK(cudaFree(copy.srcPtr.ptr));
	copy.srcPtr = wider;
	copy.dstPtr = host;
	copy.dstPtr.ptr = output;
	copy.kind = cudaMemcpyDeviceToHost;
	CHECK(cudaMemcpy3D(&copy));
	CHECK(cudaFree(copy.srcPtr.ptr));
	return (memcmp(input, output, sizeof(input)) != 0);
}

int
main(void)
{
	/* Odd byte width exposes a pitch smaller than the requested row. */
	enum { ROW_BYTES = 257, ROWS = 3 };
	char pci[sizeof("0000:00:00.0")];
	int device, matched, least, greatest;
	cudaStream_t first, second, priority;
	cudaEvent_t event;
	size_t pitch;
	void *ptr;

	CHECK(cudaGetDevice(&device));
	CHECK(cudaDeviceGetPCIBusId(pci, sizeof(pci), device));
	CHECK(cudaDeviceGetByPCIBusId(&matched, pci));
	if (matched != device)
		return (1);
	CHECK(cudaDeviceGetStreamPriorityRange(&least, &greatest));
	CHECK(cudaStreamCreate(&first));
	CHECK(cudaStreamCreateWithFlags(&second, cudaStreamNonBlocking));
	CHECK(cudaStreamCreateWithPriority(&priority, cudaStreamDefault, least));
	CHECK(cudaEventCreate(&event));
	CHECK(cudaEventRecord(event, priority));
	CHECK(cudaEventSynchronize(event));
	CHECK(cudaEventQuery(event));
	CHECK(cudaEventDestroy(event));
	CHECK(cudaStreamDestroy(priority));
	CHECK(cudaStreamDestroy(second));
	CHECK(cudaStreamDestroy(first));
	CHECK(cudaMallocPitch(&ptr, &pitch, ROW_BYTES, ROWS));
	if (pitch < ROW_BYTES || ptr == NULL)
		return (1);
	CHECK(cudaFree(ptr));
	if (check_host_allocation() != 0)
		return (1);
	return (check_pitched_volume());
}
