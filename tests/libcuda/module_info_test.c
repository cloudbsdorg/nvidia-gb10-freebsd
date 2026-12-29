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
	    ".visible .entry first()\n{\n ret;\n}\n"
	    ".visible .entry second()\n{\n ret;\n}\n";
	enum { kernel_count = 2 };
	CUmodule mod = NULL, owner = NULL;
	CUcontext ctx = NULL;
	CUfunction f = NULL;
	unsigned count = 0;

	CHECK_EQ(cuModuleGetFunctionCount(&count, NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuFuncGetModule(&owner, NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&mod, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunctionCount(NULL, mod), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleGetFunctionCount(&count, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleGetFunctionCount(&count, mod), CUDA_SUCCESS);
	CHECK_EQ(count, kernel_count);
	CHECK_EQ(cuModuleGetFunction(&f, mod, "second"), CUDA_SUCCESS);
	CHECK_EQ(cuFuncGetModule(NULL, f), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncGetModule(&owner, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncGetModule(&owner, f), CUDA_SUCCESS);
	CHECK(owner == mod);
	CHECK_EQ(cuModuleUnload(mod), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunctionCount(&count, mod), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncGetModule(&owner, f), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("module metadata"));
}
