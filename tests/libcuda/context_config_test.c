/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <limits.h>
#include "t.h"

static void
unavailable(CUresult expected)
{
	CUfunc_cache preference = CU_FUNC_CACHE_PREFER_SHARED;

	CHECK_EQ(cuCtxGetCacheConfig(&preference), expected);
	CHECK_EQ(preference, CU_FUNC_CACHE_PREFER_SHARED);
	CHECK_EQ(cuCtxSetCacheConfig(CU_FUNC_CACHE_PREFER_L1), expected);
	CHECK_EQ(cuCtxSetFlags(CU_CTX_SCHED_AUTO), expected);
}

static void
check_preference(CUfunc_cache expected)
{
	CUfunc_cache result = (CUfunc_cache)UINT_MAX;

	CHECK_EQ(cuCtxGetCacheConfig(&result), CUDA_SUCCESS);
	CHECK_EQ(result, expected);
}

int
main(void)
{
	CUcontext primary, created;
	unsigned int flags = CU_CTX_SCHED_SPIN;

	unavailable(CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	unavailable(CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&primary, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(primary), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCacheConfig(NULL), CUDA_ERROR_INVALID_VALUE);
	check_preference(CU_FUNC_CACHE_PREFER_NONE);
	CHECK_EQ(cuCtxSetCacheConfig(CU_FUNC_CACHE_PREFER_SHARED), CUDA_SUCCESS);
	check_preference(CU_FUNC_CACHE_PREFER_SHARED);
	CHECK_EQ(cuCtxSetCacheConfig((CUfunc_cache)UINT_MAX), CUDA_ERROR_INVALID_VALUE);
	check_preference(CU_FUNC_CACHE_PREFER_SHARED);
	CHECK_EQ(cuCtxSetFlags(CU_CTX_SCHED_SPIN | CU_CTX_SCHED_YIELD),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetFlags(UINT_MAX), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetFlags(CU_CTX_SCHED_SPIN), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuCtxSetFlags(CU_CTX_SCHED_AUTO), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetFlags(&flags), CUDA_SUCCESS);
	CHECK_EQ(flags, CU_CTX_SCHED_AUTO);
	CHECK_EQ(cuCtxCreate(&created, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	check_preference(CU_FUNC_CACHE_PREFER_NONE);
	CHECK_EQ(cuCtxSetCacheConfig(CU_FUNC_CACHE_PREFER_L1), CUDA_SUCCESS);
	check_preference(CU_FUNC_CACHE_PREFER_L1);
	CHECK_EQ(cuCtxSetCacheConfig(CU_FUNC_CACHE_PREFER_EQUAL), CUDA_SUCCESS);
	check_preference(CU_FUNC_CACHE_PREFER_EQUAL);
	CHECK_EQ(cuCtxSetCacheConfig(CU_FUNC_CACHE_PREFER_NONE), CUDA_SUCCESS);
	check_preference(CU_FUNC_CACHE_PREFER_NONE);
	CHECK_EQ(cuCtxDestroy(created), CUDA_SUCCESS);
	check_preference(CU_FUNC_CACHE_PREFER_SHARED);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&primary, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(primary), CUDA_SUCCESS);
	check_preference(CU_FUNC_CACHE_PREFER_NONE);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	return (t_done("Context configuration"));
}
