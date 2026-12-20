/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <stddef.h>

#include <cublas_v2.h>

static void
check_mode(cublasHandle_t handle, cublasAtomicsMode_t expected)
{
	cublasAtomicsMode_t actual;

	assert(cublasGetAtomicsMode(handle, &actual) == CUBLAS_STATUS_SUCCESS);
	assert(actual == expected);
}

int
main(void)
{
	cublasHandle_t first, second;
	cublasAtomicsMode_t mode = CUBLAS_ATOMICS_ALLOWED;
	const cublasAtomicsMode_t invalid = (cublasAtomicsMode_t)-1;

	assert(cublasCreate(&first) == CUBLAS_STATUS_SUCCESS);
	assert(cublasCreate(&second) == CUBLAS_STATUS_SUCCESS);
	check_mode(first, CUBLAS_ATOMICS_NOT_ALLOWED);
	check_mode(second, CUBLAS_ATOMICS_NOT_ALLOWED);
	assert(cublasSetAtomicsMode(NULL, CUBLAS_ATOMICS_ALLOWED) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(cublasGetAtomicsMode(NULL, &mode) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(mode == CUBLAS_ATOMICS_ALLOWED);
	assert(cublasGetAtomicsMode(first, NULL) == CUBLAS_STATUS_INVALID_VALUE);

	assert(cublasSetAtomicsMode(first, CUBLAS_ATOMICS_ALLOWED) ==
	    CUBLAS_STATUS_SUCCESS);
	check_mode(first, CUBLAS_ATOMICS_ALLOWED);
	check_mode(second, CUBLAS_ATOMICS_NOT_ALLOWED);
	assert(cublasSetAtomicsMode(first, invalid) == CUBLAS_STATUS_INVALID_VALUE);
	check_mode(first, CUBLAS_ATOMICS_ALLOWED);
	assert(cublasSetAtomicsMode(first, CUBLAS_ATOMICS_NOT_ALLOWED) ==
	    CUBLAS_STATUS_SUCCESS);
	check_mode(first, CUBLAS_ATOMICS_NOT_ALLOWED);
	assert(cublasDestroy(second) == CUBLAS_STATUS_SUCCESS);
	assert(cublasDestroy(first) == CUBLAS_STATUS_SUCCESS);
}
