/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * extras_pointer_cases.h - the helpers of the pointer mode of extras_test.c
 * and its host-alloc mode: the owner and the other device, the interior
 * aliases seen from another device and from a fresh thread, and the
 * allocation of pinned host memory.  It is included by extras_test.c after
 * its own macros and holds nothing of its own to build.
 */
#ifndef EXTRAS_POINTER_CASES_H
#define EXTRAS_POINTER_CASES_H

enum pointer_test_device {
	POINTER_OWNER_DEVICE,
	POINTER_OTHER_DEVICE,
};

/* Check interior aliases, including the byte offset reported for pinned
 * host memory. */
enum { POINTER_INTERIOR_OFFSET = 8 };

#include "pointer_vmm.h"

struct pointer_query {
	const void *pointer;
	struct cudaPointerAttributes attributes;
	cudaError_t result;
	CUresult current_result;
	CUcontext current;
};

static void *
query_pointer_on_fresh_thread(void *argument)
{
	struct pointer_query *query = argument;

	query->result = cudaPointerGetAttributes(&query->attributes,
	    query->pointer);
	query->current_result = cuCtxGetCurrent(&query->current);
	return (NULL);
}

static void
check_other_device_aliases(void *device, void *pinned)
{
	const void *device_interior = (const char *)device + POINTER_INTERIOR_OFFSET;
	const void *host_interior = (const char *)pinned + POINTER_INTERIOR_OFFSET;
	struct cudaPointerAttributes attributes;
	struct pointer_query fresh = { 0 };
	pthread_t worker;
	void *other = NULL;
	int result, selected;

	CHECK_EQ(cudaSetDevice(POINTER_OTHER_DEVICE), cudaSuccess);
	CHECK_EQ(cudaPointerGetAttributes(&attributes, device_interior), cudaSuccess);
	CHECK_EQ(attributes.type, cudaMemoryTypeDevice);
	CHECK_EQ(attributes.device, POINTER_OWNER_DEVICE);
	CHECK(attributes.devicePointer == NULL && attributes.hostPointer == NULL);
	CHECK_EQ(cudaPointerGetAttributes(&attributes, host_interior), cudaSuccess);
	CHECK_EQ(attributes.type, cudaMemoryTypeHost);
	CHECK_EQ(attributes.device, POINTER_OWNER_DEVICE);
	CHECK(attributes.devicePointer == NULL && attributes.hostPointer == host_interior);
	CHECK_EQ(cudaGetDevice(&selected), cudaSuccess);
	CHECK_EQ(selected, POINTER_OTHER_DEVICE);

	if (cudaMalloc(&other, POINTER_INTERIOR_OFFSET) == cudaSuccess) {
		fresh.pointer = other;
		result = pthread_create(&worker, NULL, query_pointer_on_fresh_thread,
		    &fresh);
		CHECK_EQ(result, 0);
		if (result == 0) {
			CHECK_EQ(pthread_join(worker, NULL), 0);
			CHECK_EQ(fresh.result, cudaSuccess);
			CHECK_EQ(fresh.attributes.type, cudaMemoryTypeDevice);
			CHECK_EQ(fresh.attributes.device, POINTER_OTHER_DEVICE);
			CHECK(fresh.attributes.devicePointer == NULL);
			CHECK_EQ(fresh.current_result, CUDA_SUCCESS);
			CHECK(fresh.current == NULL);
		}
		CHECK_EQ(cudaFree(other), cudaSuccess);
	}
	CHECK(other != NULL);
	CHECK_EQ(cudaSetDevice(POINTER_OWNER_DEVICE), cudaSuccess);
	CHECK_EQ(cudaPointerGetAttributes(&attributes, device_interior), cudaSuccess);
	CHECK(attributes.devicePointer == device_interior);
}

/* What the runtime tells of a pointer, and the registration of host memory
 * a program already holds. */
static int
host_alloc_mode(int argc, char **argv)
{
	unsigned char sample = 0;
	void *pinned = &sample;
	struct cudaPointerAttributes attributes;

	(void)argc;
	(void)argv;
	FAILS(cudaHostAlloc(NULL, sizeof(sample), cudaHostAllocDefault),
	    cudaErrorInvalidValue);
	FAILS(cudaHostAlloc(&pinned, sizeof(sample), UNKNOWN_FLAG),
	    cudaErrorInvalidValue);
	/* the three flags are taken in any combination (host_flags_test.c) */
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(sample), cudaHostAllocPortable),
	    cudaSuccess);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(sample),
	    cudaHostAllocMapped | cudaHostAllocWriteCombined), cudaSuccess);
	CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	pinned = &sample;
	FAILS(cudaHostAlloc(&pinned, SIZE_MAX, cudaHostAllocDefault),
	    cudaErrorMemoryAllocation);
	CHECK_EQ(pinned, &sample);
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(sample), cudaHostAllocDefault),
	    cudaSuccess);
	CHECK(pinned != &sample && pinned != NULL);
	if (pinned != &sample && pinned != NULL)
		CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	pinned = NULL;
	CHECK_EQ(cudaHostAlloc(&pinned, sizeof(sample), cudaHostAllocMapped),
	    cudaSuccess);
	CHECK(pinned != NULL);
	if (pinned != NULL) {
		*(unsigned char *)pinned = sample;
		CHECK_EQ(cudaPointerGetAttributes(&attributes, pinned), cudaSuccess);
		CHECK_EQ(attributes.type, cudaMemoryTypeHost);
		CHECK_EQ(attributes.hostPointer, pinned);
		CHECK(attributes.devicePointer != NULL);
		CHECK_EQ(cudaFreeHost(pinned), cudaSuccess);
	}
	pinned = &sample;
	CHECK_EQ(cudaHostAlloc(&pinned, 0, cudaHostAllocDefault), cudaSuccess);
	CHECK_EQ(pinned, NULL);
	return (t_done("host-alloc"));
}

#endif
