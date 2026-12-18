/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <stddef.h>
#include <cublas_v2.h>

int
main(void)
{
	const cublasPointerMode_t unknown_mode = (cublasPointerMode_t)-1;
	cublasPointerMode_t actual = unknown_mode;
	cublasHandle_t first, second;

	assert(cublasGetPointerMode(NULL, &actual) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(actual == unknown_mode);
	assert(cublasSetPointerMode(NULL, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(cublasCreate(&first) == CUBLAS_STATUS_SUCCESS);
	assert(cublasCreate(&second) == CUBLAS_STATUS_SUCCESS);
	assert(cublasGetPointerMode(first, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasGetPointerMode(first, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == CUBLAS_POINTER_MODE_HOST);

	assert(cublasSetPointerMode(first, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(cublasGetPointerMode(first, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == CUBLAS_POINTER_MODE_DEVICE);
	const int one_cell = 1;
	const float lhs = 2.0f, rhs = 3.0f, alpha = 1.0f, beta = 1.0f;
	float output = 4.0f;
	const float original_output = output;
	assert(cublasSgemm(first, CUBLAS_OP_N, CUBLAS_OP_N, one_cell, one_cell,
	    one_cell, &alpha, &lhs, one_cell, &rhs, one_cell, &beta, &output,
	    one_cell) == CUBLAS_STATUS_NOT_SUPPORTED);
	assert(output == original_output);
	assert(cublasGetPointerMode(second, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == CUBLAS_POINTER_MODE_HOST);

	assert(cublasSetPointerMode(first, unknown_mode) == CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasGetPointerMode(first, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == CUBLAS_POINTER_MODE_DEVICE);
	assert(cublasSetPointerMode(first, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(cublasGetPointerMode(first, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == CUBLAS_POINTER_MODE_HOST);
	assert(cublasDestroy(first) == CUBLAS_STATUS_SUCCESS);
	assert(cublasDestroy(second) == CUBLAS_STATUS_SUCCESS);
	return (0);
}
