/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "t.h"
#include "cuda_registry_internal.h"

enum { ALLOCATION_BYTES = 32, INTERIOR = 7, INVALID_POLICY = 2 };

static void
check_policy(CUdeviceptr d, unsigned expected)
{
	CUpointer_attribute attr = CU_POINTER_ATTRIBUTE_SYNC_MEMOPS;
	unsigned value = INVALID_POLICY;
	void *out = &value;

	CHECK_EQ(cuPointerGetAttribute(&value, attr, d), CUDA_SUCCESS);
	CHECK_EQ(value, expected);
	value = INVALID_POLICY;
	CHECK_EQ(cuPointerGetAttributes(1, &attr, &out, d + INTERIOR),
	    CUDA_SUCCESS);
	CHECK_EQ(value, expected);
}

static void
check_alias(CUcontext owner, CUdeviceptr d)
{
	CUcontext other, popped;
	CUdeviceptr saved;
	CUresult result;
	cuda_allocation *entry;
	unsigned on = 1;

	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&saved, ALLOCATION_BYTES), CUDA_SUCCESS);
	entry = cuda_registry_acquire_at(saved, other, &result);
	CHECK(entry != NULL);
	if (entry == NULL)
		return;
	/* Model two private address spaces reusing the same numerical VA. */
	entry->device_ptr = d;
	CHECK_EQ(cuCtxPushCurrent(owner), CUDA_SUCCESS);
	CHECK_EQ(cuPointerSetAttribute(&on, CU_POINTER_ATTRIBUTE_SYNC_MEMOPS, d),
	    CUDA_SUCCESS);
	check_policy(d, on);
	CHECK_EQ(cuCtxPopCurrent(&popped), CUDA_SUCCESS);
	check_policy(d, 0);
	entry->device_ptr = saved;
	cuda_registry_release(entry);
	CHECK_EQ(cuMemFree(saved), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	check_policy(d, on);
}

int
main(void)
{
	CUcontext ctx;
	CUdeviceptr d, other;
	const CUpointer_attribute attr = CU_POINTER_ATTRIBUTE_SYNC_MEMOPS;
	unsigned on = 1, off = 0, invalid = INVALID_POLICY;

	CHECK_EQ(cuPointerSetAttribute(&on, attr, 0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuPointerSetAttribute(&on, attr, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&d, ALLOCATION_BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&other, ALLOCATION_BYTES), CUDA_SUCCESS);
	check_policy(d, off);
	CHECK_EQ(cuPointerSetAttribute(&on, attr, d + INTERIOR), CUDA_SUCCESS);
	check_policy(d, on);
	check_policy(other, off);
	CHECK_EQ(cuPointerSetAttribute(NULL, attr, d), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuPointerSetAttribute(&invalid, attr, d), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuPointerSetAttribute(&off, CU_POINTER_ATTRIBUTE_MEMORY_TYPE, d),
	    CUDA_ERROR_INVALID_VALUE);
	check_policy(d, on);
	CHECK_EQ(cuPointerSetAttribute(&off, attr, d), CUDA_SUCCESS);
	check_policy(d, off);
	check_alias(ctx, d);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cuPointerSetAttribute(&on, attr, d), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemFree(other), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("pointer synchronization policy"));
}
