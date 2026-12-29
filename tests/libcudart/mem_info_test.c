/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Runtime memory accounting on discrete and shared-memory fake devices.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "stream_waiter.h"

/* Large enough to exercise distinct device allocations in each profile. */
#define SAMPLE_BYTES ((size_t)1 << 20)

enum test_device {
	DISCRETE_DEVICE,
	SHARED_MEMORY_DEVICE,
};

static void
check_free(size_t expected_free, size_t expected_total)
{
	size_t free_bytes = 0, total_bytes = 0;

	CHECK_EQ(cudaMemGetInfo(&free_bytes, &total_bytes), cudaSuccess);
	CHECK_EQ(free_bytes, expected_free);
	CHECK_EQ(total_bytes, expected_total);
}

static void
check_host_memory(enum test_device device)
{
	size_t before = 0, total = 0;
	void *host = NULL;

	CHECK_EQ(cudaSetDevice(device), cudaSuccess);
	CHECK_EQ(cudaMemGetInfo(&before, &total), cudaSuccess);
	CHECK(before >= SAMPLE_BYTES && before <= total);
	if (before < SAMPLE_BYTES)
		return;
	CHECK_EQ(cudaMallocHost(&host, SAMPLE_BYTES), cudaSuccess);
	check_free(device == SHARED_MEMORY_DEVICE ? before - SAMPLE_BYTES : before,
	    total);
	CHECK_EQ(cudaFreeHost(host), cudaSuccess);
	check_free(before, total);
}

static void
check_device_memory(void)
{
	size_t before = 0, total = 0, other_before = 0, other_total = 0;
	void *device = NULL;

	CHECK_EQ(cudaSetDevice(SHARED_MEMORY_DEVICE), cudaSuccess);
	CHECK_EQ(cudaMemGetInfo(&other_before, &other_total), cudaSuccess);
	CHECK_EQ(cudaSetDevice(DISCRETE_DEVICE), cudaSuccess);
	FAILS(cudaMemGetInfo(NULL, &total), cudaErrorInvalidValue);
	FAILS(cudaMemGetInfo(&before, NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaMemGetInfo(&before, &total), cudaSuccess);
	CHECK(before >= SAMPLE_BYTES && before <= total);
	if (before < SAMPLE_BYTES)
		return;

	FAILS(cudaMalloc(&device, SIZE_MAX), cudaErrorMemoryAllocation);
	check_free(before, total);
	CHECK_EQ(cudaMalloc(&device, SAMPLE_BYTES), cudaSuccess);
	check_free(before - SAMPLE_BYTES, total);
	CHECK_EQ(cudaSetDevice(SHARED_MEMORY_DEVICE), cudaSuccess);
	check_free(other_before, other_total);
	CHECK_EQ(cudaSetDevice(DISCRETE_DEVICE), cudaSuccess);
	CHECK_EQ(cudaFree(device), cudaSuccess);
	check_free(before, total);
	CHECK_EQ(cudaMalloc(&device, SAMPLE_BYTES), cudaSuccess);
	check_free(before - SAMPLE_BYTES, total);
	CHECK_EQ(cudaDeviceReset(), cudaSuccess);
	check_free(before, total);
}

static void
check_driver_context(void)
{
	CUcontext primary = NULL, other = NULL;
	CUdeviceptr allocation = 0;
	CUresult result;
	size_t before = 0, total = 0;

	CHECK_EQ(cudaSetDevice(DISCRETE_DEVICE), cudaSuccess);
	CHECK_EQ(cudaMemGetInfo(&before, &total), cudaSuccess);
	CHECK(before >= SAMPLE_BYTES);
	if (before < SAMPLE_BYTES)
		return;
	CHECK_EQ(cuCtxGetCurrent(&primary), CUDA_SUCCESS);
	result = cuCtxCreate(&other, CU_CTX_SCHED_AUTO, DISCRETE_DEVICE);
	CHECK_EQ(result, CUDA_SUCCESS);
	if (result != CUDA_SUCCESS)
		return;
	CHECK_EQ(cuCtxSetCurrent(other), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&allocation, SAMPLE_BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(primary), CUDA_SUCCESS);
	check_free(before - SAMPLE_BYTES, total);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	check_free(before, total);
}

static void
check_vmm_physical_memory(void)
{
	static const CUmemAllocationProp properties = {
		.type = CU_MEM_ALLOCATION_TYPE_PINNED,
		.requestedHandleTypes = CU_MEM_HANDLE_TYPE_NONE,
		.location = { .type = CU_MEM_LOCATION_TYPE_DEVICE, .id = DISCRETE_DEVICE },
	};
	CUmemGenericAllocationHandle handle = 0;
	CUresult result;
	size_t before = 0, total = 0, granularity = 0;

	CHECK_EQ(cudaSetDevice(DISCRETE_DEVICE), cudaSuccess);
	CHECK_EQ(cudaMemGetInfo(&before, &total), cudaSuccess);
	CHECK_EQ(cuMemGetAllocationGranularity(&granularity, &properties,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_SUCCESS);
	CHECK(granularity > 0 && before >= granularity);
	if (granularity == 0 || before < granularity)
		return;
	result = cuMemCreate(&handle, granularity, &properties, 0);
	CHECK_EQ(result, CUDA_SUCCESS);
	if (result != CUDA_SUCCESS)
		return;
	check_free(before - granularity, total);
	CHECK_EQ(cuMemRelease(handle), CUDA_SUCCESS);
	check_free(before, total);
}

static CUresult
refuse_memory_info(void *context, size_t *free_bytes, size_t *total_bytes)
{
	(void)context;
	*free_bytes = 0;
	*total_bytes = 0;
	return (CUDA_ERROR_NOT_SUPPORTED);
}

static void
check_provider_failure(void)
{
	struct CUctx_st *context = cuda_current_context();
	const cuda_provider *saved;
	cuda_provider provider;
	cuda_mem_ops operations;
	size_t free_bytes = SAMPLE_BYTES, total_bytes = SAMPLE_BYTES;

	CHECK(context != NULL);
	if (context == NULL)
		return;
	saved = context->device->provider;
	provider = *saved;
	operations = *saved->mem;
	operations.info = refuse_memory_info;
	provider.mem = &operations;
	context->device->provider = &provider;
	FAILS(cudaMemGetInfo(&free_bytes, &total_bytes), cudaErrorNotSupported);
	CHECK_EQ(free_bytes, SAMPLE_BYTES);
	CHECK_EQ(total_bytes, SAMPLE_BYTES);
	context->device->provider = saved;
}

int
main(int argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "no-device") == 0) {
		size_t free_bytes = 0, total_bytes = 0;

		FAILS(cudaMemGetInfo(&free_bytes, &total_bytes), cudaErrorNoDevice);
		return (t_done("memory info without a device"));
	}

	check_host_memory(DISCRETE_DEVICE);
	check_host_memory(SHARED_MEMORY_DEVICE);
	check_device_memory();
	check_driver_context();
	check_vmm_physical_memory();
	check_provider_failure();
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	return (t_done("device memory accounting"));
}
