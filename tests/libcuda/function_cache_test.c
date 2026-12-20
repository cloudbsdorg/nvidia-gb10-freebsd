/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <limits.h>
#include "t.h"

static void
check_hint(CUfunction f, CUfunc_cache hint, int expected)
{
	int value = INT_MIN;

	CHECK_EQ(cuFuncSetCacheConfig(f, hint), CUDA_SUCCESS);
	CHECK_EQ(cuFuncGetAttribute(&value,
	    CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT, f), CUDA_SUCCESS);
	CHECK_EQ(value, expected);
}

static void
check_banks(CUfunction f)
{
	const CUsharedconfig choices[] = {
		CU_SHARED_MEM_CONFIG_DEFAULT_BANK_SIZE,
		CU_SHARED_MEM_CONFIG_FOUR_BYTE_BANK_SIZE,
		CU_SHARED_MEM_CONFIG_EIGHT_BYTE_BANK_SIZE
	};
	CUsharedconfig banks;

	CHECK_EQ(cuCtxGetSharedMemConfig(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetSharedMemConfig((CUsharedconfig)UINT_MAX),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetSharedMemConfig(f, (CUsharedconfig)UINT_MAX),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncSetSharedMemConfig(NULL, choices[0]),
	    CUDA_ERROR_INVALID_HANDLE);
	for (size_t i = 0; i < sizeof(choices) / sizeof(choices[0]); i++) {
		CHECK_EQ(cuCtxSetSharedMemConfig(choices[i]), CUDA_SUCCESS);
		CHECK_EQ(cuFuncSetSharedMemConfig(f, choices[i]), CUDA_SUCCESS);
		banks = CU_SHARED_MEM_CONFIG_DEFAULT_BANK_SIZE;
		CHECK_EQ(cuCtxGetSharedMemConfig(&banks), CUDA_SUCCESS);
		CHECK_EQ(banks, CU_SHARED_MEM_CONFIG_FOUR_BYTE_BANK_SIZE);
	}
}

int
main(void)
{
	static const char image[] = ".version 7.8\n.target sm_80\n.address_size 64\n"
	    ".visible .entry kernel()\n{\n ret;\n}\n";
	CUcontext ctx, other;
	CUmodule mod;
	CUfunction f;
	CUfunc_cache pref;
	CUsharedconfig banks = CU_SHARED_MEM_CONFIG_EIGHT_BYTE_BANK_SIZE;
	int value;
	enum { EQUAL_PARTITION_PERCENT = 50 };

	CHECK_EQ(cuFuncSetCacheConfig(NULL, CU_FUNC_CACHE_PREFER_NONE),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuCtxGetSharedMemConfig(&banks), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuCtxSetSharedMemConfig(banks), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuFuncSetSharedMemConfig(NULL, banks),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(banks, CU_SHARED_MEM_CONFIG_EIGHT_BYTE_BANK_SIZE);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetCacheConfig(NULL, CU_FUNC_CACHE_PREFER_NONE),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxGetSharedMemConfig(&banks), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetSharedMemConfig(banks), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuFuncSetSharedMemConfig(NULL, banks),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(banks, CU_SHARED_MEM_CONFIG_EIGHT_BYTE_BANK_SIZE);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&mod, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, mod, "kernel"), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetCacheConfig(NULL, CU_FUNC_CACHE_PREFER_NONE),
	    CUDA_ERROR_INVALID_HANDLE);
	check_banks(f);
	check_hint(f, CU_FUNC_CACHE_PREFER_L1, CU_SHAREDMEM_CARVEOUT_MAX_L1);
	check_hint(f, CU_FUNC_CACHE_PREFER_SHARED, CU_SHAREDMEM_CARVEOUT_MAX_SHARED);
	check_hint(f, CU_FUNC_CACHE_PREFER_EQUAL, EQUAL_PARTITION_PERCENT);
	CHECK_EQ(cuFuncSetCacheConfig(f, (CUfunc_cache)UINT_MAX),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetAttribute(&value,
	    CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT, f), CUDA_SUCCESS);
	CHECK_EQ(value, EQUAL_PARTITION_PERCENT);
	CHECK_EQ(cuCtxGetCacheConfig(&pref), CUDA_SUCCESS);
	CHECK_EQ(pref, CU_FUNC_CACHE_PREFER_NONE);
	check_hint(f, CU_FUNC_CACHE_PREFER_NONE, CU_SHAREDMEM_CARVEOUT_DEFAULT);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetCacheConfig(f, CU_FUNC_CACHE_PREFER_SHARED),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuFuncSetSharedMemConfig(f, banks), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(mod), CUDA_SUCCESS);
	CHECK_EQ(cuFuncSetCacheConfig(f, CU_FUNC_CACHE_PREFER_SHARED),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncSetSharedMemConfig(f, banks), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("Function cache hints"));
}
