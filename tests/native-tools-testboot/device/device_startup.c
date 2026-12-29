/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <stdio.h>
#include <cuda_runtime_api.h>
#include <cublas_v2.h>

#define BLAS(call) do { \
	printf("%s\n", #call); \
	assert((call) == CUBLAS_STATUS_SUCCESS); \
} while (0)

int
main(void)
{
	enum { WORKSPACE_BYTES = 1 << 20 };
	cublasHandle_t handle;
	cudaStream_t stream;
	void *workspace;
	int version;
	float sent = 1, result = 0;

	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cudaMalloc(&workspace, WORKSPACE_BYTES) == cudaSuccess);
	BLAS(cublasCreate(&handle));
	BLAS(cublasGetVersion(handle, &version));
	assert(version > 0);
	BLAS(cublasSetStream(handle, stream));
	BLAS(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST));
	BLAS(cublasSetWorkspace(handle, workspace, WORKSPACE_BYTES));
	BLAS(cublasSetVector(1, sizeof(sent), &sent, 1, workspace, 1));
	BLAS(cublasGetVector(1, sizeof(result), workspace, 1, &result, 1));
	assert(sent == result);
	BLAS(cublasDestroy(handle));
	assert(cudaFree(workspace) == cudaSuccess);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
	return (0);
}
