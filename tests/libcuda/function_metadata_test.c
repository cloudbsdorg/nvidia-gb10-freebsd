/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "t.h"

int
main(void)
{
	static const char image[] = ".version 7.8\n.target sm_80\n.address_size 64\n"
	    ".visible .entry padded(.param .u32 n, .param .u64 addr)\n"
	    "{\n ret;\n}\n";
	enum { count_index, address_index, parameter_count };
	CUmoduleLoadingMode mode = CU_MODULE_LAZY_LOADING;
	CUmodule module = NULL;
	CUfunction function = NULL;
	CUcontext ctx;
	const char *name = NULL;
	size_t offset = 0, size = 0;

	CHECK_EQ(cuModuleGetLoadingMode(&mode), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuFuncGetName(&name, NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuFuncGetParamInfo(NULL, count_index, &offset, &size),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuFuncLoad(NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuFuncLoad(NULL), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuModuleGetLoadingMode(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetLoadingMode(&mode), CUDA_SUCCESS);
	CHECK_EQ(mode, CU_MODULE_EAGER_LOADING);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&module, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&function, module, "padded"), CUDA_SUCCESS);
	CHECK_EQ(cuFuncLoad(NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncLoad(function), CUDA_SUCCESS);
	CHECK_EQ(cuFuncLoad(function), CUDA_SUCCESS);
	CUcontext other;
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuFuncLoad(function), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuFuncGetName(NULL, function), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetName(&name, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetName(&name, function), CUDA_SUCCESS);
	CHECK_STR(name, "padded");
	CHECK_EQ(cuFuncGetParamInfo(NULL, count_index, &offset, &size),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetParamInfo(function, count_index, NULL, &size),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetParamInfo(function, address_index, &offset, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(offset, sizeof(uint64_t));
	CHECK_EQ(cuFuncGetParamInfo(function, count_index, &offset, &size),
	    CUDA_SUCCESS);
	CHECK_EQ(offset, 0);
	CHECK_EQ(size, sizeof(uint32_t));
	CHECK_EQ(cuFuncGetParamInfo(function, address_index, &offset, &size),
	    CUDA_SUCCESS);
	CHECK_EQ(offset, sizeof(uint64_t));
	CHECK_EQ(size, sizeof(uint64_t));
	CHECK_EQ(cuFuncGetParamInfo(function, parameter_count, &offset, &size),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetParamInfo(function, SIZE_MAX, &offset, &size),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(offset, sizeof(uint64_t));
	CHECK_EQ(size, sizeof(uint64_t));
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	CHECK_EQ(cuFuncLoad(function), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncGetName(&name, function), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetParamInfo(function, address_index, &offset, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(offset, sizeof(uint64_t));
	CHECK_EQ(cuFuncGetParamInfo(function, count_index, &offset, &size),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("Function metadata and loading mode"));
}
