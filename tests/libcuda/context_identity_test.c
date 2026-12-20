/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#ifdef CUDA_NATIVE_TESTING
#include <limits.h>
#include "cuda_registry_internal.h"
#endif
#include "t.h"

/* The 3.2 context ABI uses size_t for allocation and transfer sizes. */
#define CONTEXT_API_VERSION 3020U

int
main(void)
{
	CUcontext primary, again, created;
	unsigned int version = 0;
	unsigned long long first = 0, second = 0, id = 0;

	CHECK_EQ(cuCtxGetApiVersion(NULL, &version), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuCtxGetId(NULL, &id), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetApiVersion(NULL, &version), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxGetId(NULL, &id), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&primary, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetApiVersion(primary, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetId(primary, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetApiVersion(primary, &version), CUDA_SUCCESS);
	CHECK_EQ(version, CONTEXT_API_VERSION);
	CHECK_EQ(cuCtxGetId(primary, &first), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&again, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetId(again, &id), CUDA_SUCCESS);
	CHECK_EQ(id, first);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(primary), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&created, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetId(NULL, &second), CUDA_SUCCESS);
	CHECK(second != first);
	CHECK_EQ(cuCtxGetId(created, &id), CUDA_SUCCESS);
	CHECK_EQ(id, second);
	CHECK_EQ(cuCtxGetId(primary, &id), CUDA_SUCCESS);
	CHECK_EQ(id, first);
	version = 0;
	CHECK_EQ(cuCtxGetApiVersion(NULL, &version), CUDA_SUCCESS);
	CHECK_EQ(version, CONTEXT_API_VERSION);
	CHECK_EQ(cuCtxDestroy(created), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetId(NULL, &id), CUDA_SUCCESS);
	CHECK_EQ(id, first);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetId(primary, &id), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(id, first);
	version = 0;
	CHECK_EQ(cuCtxGetApiVersion(primary, &version), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(version, 0);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&again, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetId(again, &id), CUDA_SUCCESS);
	CHECK(id != first && id != second);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
#ifdef CUDA_NATIVE_TESTING
	/* Exhaust the ID space after allocating one ID. Existing IDs must
	 * still be readable, and a failed query must preserve the output. */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&primary, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetId(primary, &first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&created, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	registry.last_context_id = ULLONG_MAX;
	CHECK_EQ(cuCtxGetId(primary, &id), CUDA_SUCCESS);
	CHECK_EQ(id, first);
	CHECK_EQ(cuCtxGetId(created, &id), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(id, first);
	CHECK_EQ(cuCtxDestroy(created), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
#endif
	return (t_done("Context ID and API version"));
}
