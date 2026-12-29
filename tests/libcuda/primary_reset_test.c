/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "cuda_internal.h"
#include "t.h"

static CUresult
fail_create(unsigned index, void **context)
{
	(void)index;
	(void)context;
	return (CUDA_ERROR_OUT_OF_MEMORY);
}

static void
check_failed_reset(CUcontext primary, CUdeviceptr d, CUstream stream)
{
	const cuda_provider *original = primary->device->provider;
	cuda_provider provider = *original;
	cuda_mem_ops memory = *original->mem;
	unsigned char byte;
	CUfunc_cache hint;

	memory.context_create = fail_create;
	provider.mem = &memory;
	primary->device->provider = &provider;
	CHECK_EQ(cuDevicePrimaryCtxReset(0), CUDA_ERROR_OUT_OF_MEMORY);
	primary->device->provider = original;
	CHECK_EQ(cuStreamQuery(stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&byte, d, sizeof(byte)), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCacheConfig(&hint), CUDA_SUCCESS);
	CHECK_EQ(hint, CU_FUNC_CACHE_PREFER_SHARED);
}

static CUresult (*destroy_context)(void *);

static CUresult
close_error(void *context)
{
	CUresult result = destroy_context(context);

	return (result == CUDA_SUCCESS ? CUDA_ERROR_UNKNOWN : result);
}

static void
check_close_error(CUcontext primary)
{
	const cuda_provider *original = primary->device->provider;
	cuda_provider provider = *original;
	cuda_mem_ops memory = *original->mem;

	destroy_context = memory.context_destroy;
	memory.context_destroy = close_error;
	provider.mem = &memory;
	primary->device->provider = &provider;
	CHECK_EQ(cuDevicePrimaryCtxReset(0), CUDA_ERROR_UNKNOWN);
	primary->device->provider = original;
}

static void
check_active(int expected)
{
	int active = -1;
	unsigned int flags;

	CHECK_EQ(cuDevicePrimaryCtxGetState(0, &flags, &active), CUDA_SUCCESS);
	CHECK_EQ(active, expected);
	CHECK_EQ(flags, CU_CTX_SCHED_AUTO);
}

int
main(void)
{
	CUcontext primary, second, other, current;
	CUdeviceptr d, keep;
	CUstream stream;
	CUevent event;
	CUfunc_cache hint;
	unsigned char byte = 0;
	unsigned long long before, after;

	CHECK_EQ(cuDevicePrimaryCtxReset(0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxReset(-1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDevicePrimaryCtxReset(0), CUDA_SUCCESS);
	check_active(0);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&primary, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&second, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(primary), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCacheConfig(CU_FUNC_CACHE_PREFER_SHARED), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&d, sizeof(byte)), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuStreamGetId(NULL, &before), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&event, CU_EVENT_DEFAULT), CUDA_SUCCESS);
	check_failed_reset(primary, d, stream);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&keep, sizeof(byte)), CUDA_SUCCESS);
	check_close_error(primary);
	check_active(1);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == other);
	CHECK_EQ(cuMemcpyDtoH(&byte, keep, sizeof(byte)), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(keep), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == primary);
	CHECK_EQ(cuCtxGetCacheConfig(&hint), CUDA_SUCCESS);
	CHECK_EQ(hint, CU_FUNC_CACHE_PREFER_NONE);
	CHECK_EQ(cuStreamGetId(NULL, &after), CUDA_SUCCESS);
	CHECK(before != after);
	CHECK_EQ(cuStreamQuery(stream), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventQuery(event), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemcpyDtoH(&byte, d, sizeof(byte)), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAlloc(&d, sizeof(byte)), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	check_active(1);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	check_active(0);
	return (t_done("Primary context reset"));
}
