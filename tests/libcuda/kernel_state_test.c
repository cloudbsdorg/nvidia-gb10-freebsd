/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "t.h"

enum { KERNEL_COUNT = 2 };

int
main(void)
{
	static const char image[] = ".version 7.8\n.target sm_80\n.address_size 64\n"
	    ".visible .entry first()\n{\n ret;\n}\n"
	    ".visible .entry second()\n{\n ret;\n}\n";
	CUcontext ctx, other;
	CUmodule mod = NULL;
	CUfunction first = NULL, second = NULL, functions[KERNEL_COUNT + 1] = { NULL };
	CUfunctionLoadingState state = CU_FUNCTION_LOADING_STATE_MAX;

	CHECK_EQ(cuModuleEnumerateFunctions(functions, KERNEL_COUNT, NULL),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuFuncIsLoaded(&state, NULL), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&mod, image), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&first, mod, "first"), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&second, mod, "second"), CUDA_SUCCESS);
	functions[0] = second;
	functions[1] = functions[KERNEL_COUNT] = first;
	CHECK_EQ(cuModuleEnumerateFunctions(NULL, KERNEL_COUNT, mod),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleEnumerateFunctions(functions, KERNEL_COUNT, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleEnumerateFunctions(functions, 0, mod), CUDA_SUCCESS);
	CHECK(functions[0] == second);
	CHECK_EQ(cuModuleEnumerateFunctions(functions, 1, mod), CUDA_SUCCESS);
	CHECK(functions[0] == first && functions[1] == first);
	CHECK_EQ(cuModuleEnumerateFunctions(functions, KERNEL_COUNT + 1, mod),
	    CUDA_SUCCESS);
	CHECK(functions[KERNEL_COUNT] == first);
	CHECK_EQ(cuFuncIsLoaded(&state, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(state, CU_FUNCTION_LOADING_STATE_MAX);
	CHECK(functions[0] == first && functions[1] == second);
	CHECK_EQ(cuFuncIsLoaded(NULL, first), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuFuncIsLoaded(&state, first), CUDA_SUCCESS);
	CHECK_EQ(state, CU_FUNCTION_LOADING_STATE_LOADED);
	CHECK_EQ(cuFuncLoad(first), CUDA_SUCCESS);
	CHECK_EQ(cuFuncIsLoaded(&state, first), CUDA_SUCCESS);
	CHECK_EQ(state, CU_FUNCTION_LOADING_STATE_LOADED);
	functions[0] = second;
	functions[1] = first;
	state = CU_FUNCTION_LOADING_STATE_MAX;
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuFuncIsLoaded(&state, first), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuModuleEnumerateFunctions(functions, KERNEL_COUNT, mod),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleEnumerateFunctions(functions, KERNEL_COUNT, mod),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuFuncIsLoaded(&state, first), CUDA_ERROR_INVALID_CONTEXT);
	CHECK(functions[0] == second && functions[1] == first);
	CHECK_EQ(state, CU_FUNCTION_LOADING_STATE_MAX);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(mod), CUDA_SUCCESS);
	CHECK_EQ(cuFuncLoad(first), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuFuncIsLoaded(&state, second), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuModuleEnumerateFunctions(functions, KERNEL_COUNT, mod),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK(functions[0] == second && functions[1] == first);
	CHECK_EQ(state, CU_FUNCTION_LOADING_STATE_MAX);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("Eager kernel state and enumeration"));
}
