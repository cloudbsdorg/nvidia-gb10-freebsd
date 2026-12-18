/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "vector_update_fixture.h"

static void
check_axpy(cublasHandle_t handle)
{
	const real zero = 0;
	const real na = NAN;
	const real precise = 1 + REAL_EPSILON;
	const real expected = factor * precise;
	real actual = 0;
	real y[STORAGE];

	memcpy(y, vector_y, sizeof(y));
	assert(AXPY(NULL, LENGTH, &factor, vector_x, STRIDE, y, STRIDE) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(AXPY(handle, -1, NULL, NULL, 0, NULL, 0) == CUBLAS_STATUS_SUCCESS);
	assert(AXPY(handle, LENGTH, NULL, vector_x, STRIDE, y, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(AXPY(handle, LENGTH, &factor, NULL, STRIDE, y, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(AXPY(handle, LENGTH, &factor, vector_x, STRIDE, NULL, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(AXPY(handle, LENGTH, &factor, vector_x, 0, y, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(AXPY(handle, LENGTH, &factor, vector_x, STRIDE, y, 0) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(AXPY(handle, 1, &zero, &na, 1, y, 1) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(AXPY(handle, LENGTH, &factor, vector_x, STRIDE, y, STRIDE) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	expect_storage(y, vector_y);

	assert(AXPY(handle, LENGTH, &factor, vector_x, -STRIDE, y, STRIDE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(y[FIRST] == factor * vector_x[LAST] + vector_y[FIRST]);
	assert(y[MIDDLE] == factor * vector_x[MIDDLE] + vector_y[MIDDLE]);
	assert(y[LAST] == factor * vector_x[FIRST] + vector_y[LAST]);
	assert(y[1] == PAD_VALUE && y[MIDDLE + 1] == PAD_VALUE);
	assert(AXPY(handle, 1, &factor, &precise, 1, &actual, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(actual == expected);
}

static void
check_copy(cublasHandle_t handle)
{
	const real expected[STORAGE] = {
		[FIRST] = vector_x[LAST], [1] = PAD_VALUE,
		[MIDDLE] = vector_x[MIDDLE], [MIDDLE + 1] = PAD_VALUE,
		[LAST] = vector_x[FIRST]
	};
	const int64_t large = INT_MAX;
	real y[STORAGE];

	memcpy(y, vector_y, sizeof(y));
	assert(COPY(NULL, LENGTH, vector_x, STRIDE, y, STRIDE) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(COPY(handle, 0, NULL, 0, NULL, 0) == CUBLAS_STATUS_SUCCESS);
	assert(COPY(handle, LENGTH, NULL, STRIDE, y, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(COPY(handle, LENGTH, vector_x, STRIDE, NULL, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(COPY(handle, LENGTH, vector_x, 0, y, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(COPY(handle, LENGTH, vector_x, STRIDE, y, 0) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(COPY(handle, (int)large, vector_x, INT_MIN, y, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(COPY(handle, (int)large, vector_x, STRIDE, y, INT_MAX) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(COPY(handle, LENGTH, (const real *)UINTPTR_MAX, STRIDE, y, STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	expect_storage(y, vector_y);

	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(COPY(handle, LENGTH, vector_x, STRIDE, y, -STRIDE) ==
	    CUBLAS_STATUS_SUCCESS);
	expect_storage(y, expected);
	assert(COPY(handle, LENGTH, y, STRIDE, y, STRIDE) == CUBLAS_STATUS_SUCCESS);
	expect_storage(y, expected);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
}

int
main(int argc, char **argv)
{
	cublasHandle_t handle;

	assert(argc == 2);
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	if (strcmp(argv[1], "axpy") == 0) {
		check_axpy(handle);
		puts("ok   " AXPY_NAME " host");
	} else if (strcmp(argv[1], "copy") == 0) {
		check_copy(handle);
		puts("ok   " COPY_NAME " host");
	} else {
		return (EXIT_FAILURE);
	}
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (EXIT_SUCCESS);
}
