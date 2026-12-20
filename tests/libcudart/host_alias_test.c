/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>

#include <cuda_runtime_api.h>

#include "cudart_internal.h"
#include "stream_waiter.h"

/* Keep the failure in the test when the Runtime entry point is absent. */
#pragma weak cudaHostGetDevicePointer

enum {
	HOST_ALIAS_DEFAULT_FLAGS = 0,
	FIRST_DEVICE = 0,
	SECOND_DEVICE = 1,
	ALLOCATED_BYTES = 2,
	HOST_ALIAS_PATTERN = 0xa5,
};

static void
check_driver_without_alias_lookup(void *host)
{
	struct cudart_driver_table saved = cudart_driver_api;
	void *address = host;

	cudart_driver_api.cuMemHostGetDevicePointer = NULL;
	FAILS(cudaHostGetDevicePointer(&address, host, HOST_ALIAS_DEFAULT_FLAGS),
	    cudaErrorNotSupported);
	CHECK_EQ(address, host);
	cudart_driver_api = saved;
}

static void
check_pinned_alias(unsigned char *host)
{
	void *address = host;
	void *interior = NULL;

	FAILS(cudaHostGetDevicePointer(NULL, host, HOST_ALIAS_DEFAULT_FLAGS),
	    cudaErrorInvalidValue);
	FAILS(cudaHostGetDevicePointer(&address, NULL, HOST_ALIAS_DEFAULT_FLAGS),
	    cudaErrorInvalidValue);
	FAILS(cudaHostGetDevicePointer(&address, host, UNKNOWN_FLAG),
	    cudaErrorInvalidValue);
	FAILS(cudaHostGetDevicePointer(&address, host + ALLOCATED_BYTES,
	    HOST_ALIAS_DEFAULT_FLAGS), cudaErrorInvalidValue);
	CHECK_EQ(address, host);

	CHECK_EQ(cudaHostGetDevicePointer(&address, host, HOST_ALIAS_DEFAULT_FLAGS),
	    cudaSuccess);
	CHECK_EQ(cudaHostGetDevicePointer(&interior, host + 1,
	    HOST_ALIAS_DEFAULT_FLAGS), cudaSuccess);
	CHECK(address != NULL);
	CHECK_EQ((uintptr_t)interior, (uintptr_t)address + 1);
	CHECK_EQ(cuMemsetD8((CUdeviceptr)(uintptr_t)interior, HOST_ALIAS_PATTERN,
	    sizeof(*host)), CUDA_SUCCESS);
	CHECK_EQ(host[1], HOST_ALIAS_PATTERN);

	CHECK_EQ(cudaSetDevice(SECOND_DEVICE), cudaSuccess);
	FAILS(cudaHostGetDevicePointer(&interior, host, HOST_ALIAS_DEFAULT_FLAGS),
	    cudaErrorInvalidResourceHandle);
	CHECK_EQ((uintptr_t)interior, (uintptr_t)address + 1);
	CHECK_EQ(cudaSetDevice(FIRST_DEVICE), cudaSuccess);
}

int
main(void)
{
	void *allocation = NULL;
	unsigned char unpinned = 0;
	void *address = &unpinned;

	CHECK(cudaHostGetDevicePointer != NULL);
	if (cudaHostGetDevicePointer == NULL)
		return (t_done("Runtime pinned host alias"));
	CHECK_EQ(cudaSetDevice(FIRST_DEVICE), cudaSuccess);
	FAILS(cudaHostGetDevicePointer(&address, &unpinned, HOST_ALIAS_DEFAULT_FLAGS),
	    cudaErrorInvalidValue);
	CHECK_EQ(address, &unpinned);
	CHECK_EQ(cudaHostAlloc(&allocation, ALLOCATED_BYTES, cudaHostAllocMapped),
	    cudaSuccess);
	CHECK(allocation != NULL);
	if (allocation != NULL) {
		check_pinned_alias(allocation);
		check_driver_without_alias_lookup(allocation);
		CHECK_EQ(cudaFreeHost(allocation), cudaSuccess);
	}
	return (t_done("Runtime pinned host alias"));
}
