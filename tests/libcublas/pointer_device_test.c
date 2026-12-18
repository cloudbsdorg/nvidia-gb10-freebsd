/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <stdbool.h>
#include <string.h>

#include <cuda_runtime_api.h>
#include <cublas_v2.h>

int
main(int argc, char **argv)
{
	enum { SINGLE_CELL = 1 };
	const float alpha = 2.0f, beta = 3.0f;
	const float lhs = 4.0f, rhs = 5.0f, initial = 6.0f;
	const float expected = alpha * lhs * rhs + beta * initial;
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const cublasOperation_t op = CUBLAS_OP_N;
	cudaStream_t stream;
	cublasHandle_t handle;
	float *device_alpha, *device_beta, *device_lhs, *device_rhs, *device_out;
	float actual;

	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cudaMalloc((void **)&device_alpha, sizeof(alpha)) == cudaSuccess);
	assert(cudaMalloc((void **)&device_beta, sizeof(beta)) == cudaSuccess);
	assert(cudaMalloc((void **)&device_lhs, sizeof(lhs)) == cudaSuccess);
	assert(cudaMalloc((void **)&device_rhs, sizeof(rhs)) == cudaSuccess);
	assert(cudaMalloc((void **)&device_out, sizeof(initial)) == cudaSuccess);
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);

	assert(cudaMemcpyAsync(device_alpha, &alpha, sizeof(alpha),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cudaMemcpyAsync(device_beta, &beta, sizeof(beta),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cudaMemcpyAsync(device_lhs, &lhs, sizeof(lhs),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cudaMemcpyAsync(device_rhs, &rhs, sizeof(rhs),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cudaMemcpyAsync(device_out, &initial, sizeof(initial),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);

	assert(cublasSgemm(handle, op, op, SINGLE_CELL, SINGLE_CELL, SINGLE_CELL,
	    NULL, device_lhs, SINGLE_CELL, device_rhs, SINGLE_CELL,
	    device_beta, device_out, SINGLE_CELL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasSgemm(handle, op, op, SINGLE_CELL, SINGLE_CELL, SINGLE_CELL,
	    device_alpha, device_lhs, SINGLE_CELL, device_rhs, SINGLE_CELL,
	    NULL, device_out, SINGLE_CELL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasSgemm(handle, op, op, SINGLE_CELL, SINGLE_CELL, SINGLE_CELL,
	    device_alpha, device_lhs, SINGLE_CELL, device_rhs, SINGLE_CELL,
	    device_beta, device_out, SINGLE_CELL) == CUBLAS_STATUS_SUCCESS);

	assert(cudaMemcpyAsync(&actual, device_out, sizeof(actual),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	assert(actual == (fake ? initial : expected));

	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	assert(cudaFree(device_out) == cudaSuccess);
	assert(cudaFree(device_rhs) == cudaSuccess);
	assert(cudaFree(device_lhs) == cudaSuccess);
	assert(cudaFree(device_beta) == cudaSuccess);
	assert(cudaFree(device_alpha) == cudaSuccess);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
	return (0);
}
