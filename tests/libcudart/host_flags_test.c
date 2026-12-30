/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * host_flags_test.c - cudaHostAlloc and cudaHostGetFlags: the three flags in
 * any combination, any other bit refused, the device pointer of mapped
 * memory (also at an offset), none for memory that was not mapped, copies of
 * every kind of pinned memory, and every way of freeing it.
 */
#include <stdint.h>
#include <string.h>

#include <cuda_runtime_api.h>

#include "cudart_internal.h"
#include "stream_waiter.h"
#include "../libcuda/host_flags.h"

enum {
	AREA_BYTES = HF_AREA_BYTES, OFFSET = HF_OFFSET, PATTERN = HF_PATTERN,
	ALL_FLAGS = cudaHostAllocPortable | cudaHostAllocMapped |
	    cudaHostAllocWriteCombined
};

static void
check_each_combination(void)
{
	unsigned int flags, got;
	void *host;

	for (flags = 0; flags <= ALL_FLAGS; flags++) {
		host = NULL;
		got = 0xdeadbeefU;
		CHECK_EQ(cudaHostAlloc(&host, AREA_BYTES, flags), cudaSuccess);
		CHECK(host != NULL);
		if (host == NULL)
			continue;
		CHECK_EQ(cudaHostGetFlags(&got, host), cudaSuccess);
		CHECK_EQ(got, flags);
		got = 0xdeadbeefU;
		CHECK_EQ(cudaHostGetFlags(&got, (char *)host + OFFSET),
		    cudaSuccess);
		CHECK_EQ(got, flags);
		CHECK_EQ(cudaFreeHost(host), cudaSuccess);
		/* gone: no flags to report */
		FAILS(cudaHostGetFlags(&got, host), cudaErrorInvalidValue);
	}
}

static void
check_refusals(void)
{
	unsigned int i, got = 7;
	void *host;

	for (i = 0; i < sizeof(hf_bad_flags) / sizeof(hf_bad_flags[0]); i++) {
		host = (void *)(uintptr_t)0x1234;
		FAILS(cudaHostAlloc(&host, AREA_BYTES, hf_bad_flags[i]),
		    cudaErrorInvalidValue);
		CHECK_EQ(host, (void *)(uintptr_t)0x1234);
	}
	FAILS(cudaHostAlloc(NULL, AREA_BYTES, 0), cudaErrorInvalidValue);
	FAILS(cudaHostGetFlags(NULL, &got), cudaErrorInvalidValue);
	FAILS(cudaHostGetFlags(&got, NULL), cudaErrorInvalidValue);
	FAILS(cudaHostGetFlags(&got, &got), cudaErrorInvalidValue);
	CHECK_EQ(got, 7);
}

/* "cudaHostGetDevicePointer() will fail if the cudaHostAllocMapped flag was
 * not specified at the time the memory was allocated" (CUDA Runtime API,
 * Memory Management, cudaHostGetDevicePointer). */
static void
check_device_pointer(void)
{
	static const unsigned int unmapped[] = { cudaHostAllocDefault,
	    cudaHostAllocPortable, cudaHostAllocWriteCombined };
	static const unsigned int mapped[] = { cudaHostAllocMapped,
	    cudaHostAllocMapped | cudaHostAllocPortable,
	    cudaHostAllocMapped | cudaHostAllocWriteCombined, ALL_FLAGS };
	void *host = NULL, *alias = NULL, *inside = NULL;
	struct cudaPointerAttributes attrs;
	unsigned int i;

	for (i = 0; i < sizeof(unmapped) / sizeof(unmapped[0]); i++) {
		alias = NULL;
		CHECK_EQ(cudaHostAlloc(&host, AREA_BYTES, unmapped[i]),
		    cudaSuccess);
		FAILS(cudaHostGetDevicePointer(&alias, host, 0),
		    cudaErrorInvalidValue);
		CHECK(alias == NULL);
		/* all pinned memory is host memory with a device address for
		 * the pointer query (the unified address space) */
		CHECK_EQ(cudaPointerGetAttributes(&attrs, host), cudaSuccess);
		CHECK_EQ(attrs.type, cudaMemoryTypeHost);
		CHECK(attrs.devicePointer != NULL);
		CHECK_EQ(cudaFreeHost(host), cudaSuccess);
	}
	for (i = 0; i < sizeof(mapped) / sizeof(mapped[0]); i++) {
		CHECK_EQ(cudaHostAlloc(&host, AREA_BYTES, mapped[i]),
		    cudaSuccess);
		CHECK_EQ(cudaHostGetDevicePointer(&alias, host, 0), cudaSuccess);
		CHECK(alias != NULL);
		CHECK_EQ(cudaHostGetDevicePointer(&inside, (char *)host + OFFSET,
		    0), cudaSuccess);
		CHECK_EQ((uintptr_t)inside, (uintptr_t)alias + OFFSET);
		FAILS(cudaHostGetDevicePointer(&inside, (char *)host +
		    AREA_BYTES, 0), cudaErrorInvalidValue);
		memset(host, 0, AREA_BYTES);
		CHECK_EQ(cuMemsetD8((CUdeviceptr)(uintptr_t)inside, PATTERN, 1),
		    CUDA_SUCCESS);
		CHECK_EQ(((unsigned char *)host)[OFFSET], PATTERN);
		CHECK_EQ(((unsigned char *)host)[OFFSET - 1], 0);
		CHECK_EQ(cudaFreeHost(host), cudaSuccess);
	}
}

/* Copies from and to every kind of pinned memory, and a free of each. */
static void
check_copies(void)
{
	unsigned char *host, back = 0;
	unsigned int flags;
	void *device, *p;

	CHECK_EQ(cudaMalloc(&device, AREA_BYTES), cudaSuccess);
	for (flags = 0; flags <= ALL_FLAGS; flags++) {
		CHECK_EQ(cudaHostAlloc(&p, AREA_BYTES, flags), cudaSuccess);
		host = p;
		host[OFFSET] = (unsigned char)(PATTERN + flags);
		CHECK_EQ(cudaMemcpy(device, host, AREA_BYTES,
		    cudaMemcpyHostToDevice), cudaSuccess);
		host[OFFSET] = 0;
		CHECK_EQ(cudaMemcpy(host, device, AREA_BYTES,
		    cudaMemcpyDeviceToHost), cudaSuccess);
		back = host[OFFSET];
		CHECK_EQ(back, (unsigned char)(PATTERN + flags));
		CHECK_EQ(cudaFreeHost(host), cudaSuccess);
	}
	CHECK_EQ(cudaFree(device), cudaSuccess);
	/* cudaMallocHost is cudaHostAlloc without flags */
	CHECK_EQ(cudaMallocHost(&p, AREA_BYTES), cudaSuccess);
	flags = 7;
	CHECK_EQ(cudaHostGetFlags(&flags, p), cudaSuccess);
	CHECK_EQ(flags, cudaHostAllocDefault);
	CHECK_EQ(cudaFreeHost(p), cudaSuccess);
}

int
main(void)
{
	CHECK_EQ(cudaSetDevice(0), cudaSuccess);
	check_each_combination();
	check_refusals();
	check_device_pointer();
	check_copies();
	return (t_done("Runtime pinned host flags"));
}
