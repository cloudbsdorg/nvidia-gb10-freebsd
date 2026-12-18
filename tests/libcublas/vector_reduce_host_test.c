/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <float.h>
#include <limits.h>

#include <cublas_v2.h>

#ifdef VECTOR_TEST_DOUBLE
typedef double real;
#define AMAX cublasIdamax
#define ASUM cublasDasum
#define REAL_EPSILON DBL_EPSILON
#else
typedef float real;
#define AMAX cublasIsamax
#define ASUM cublasSasum
#define REAL_EPSILON FLT_EPSILON
#endif

/* Values at the unused addresses would change either reduction if read. */
enum {
	COUNT = 3, STRIDE = 2, STORAGE = (COUNT - 1) * STRIDE + 1,
	TIE_WINNER = 2, INVALID_INDEX = -1, NEGATIVE_COUNT = -1
};
static const real maximum = 8, padding = -999;

static void
check_valid(cublasHandle_t handle)
{
	const real precise = 1 + REAL_EPSILON;
	const real expected_sum = 1 + maximum + maximum;
	const real x[STORAGE] = { 1, padding, -maximum, padding, maximum };
	const real y[STORAGE] = { 1, padding, -1, padding, precise };
	const real zero[STORAGE] = { -0.0, padding, 0.0, padding, -0.0 };
	real sum = padding;
	int index = INVALID_INDEX;

	assert(AMAX(handle, COUNT, x, STRIDE, &index) == CUBLAS_STATUS_SUCCESS);
	assert(index == TIE_WINNER);
	assert(AMAX(handle, COUNT, y, STRIDE, &index) == CUBLAS_STATUS_SUCCESS);
	assert(index == COUNT);
	assert(AMAX(handle, COUNT, zero, STRIDE, &index) == CUBLAS_STATUS_SUCCESS);
	assert(index == 1);
	assert(ASUM(handle, COUNT, x, STRIDE, &sum) == CUBLAS_STATUS_SUCCESS);
	assert(sum == expected_sum);
	assert(ASUM(handle, 1, &precise, 1, &sum) == CUBLAS_STATUS_SUCCESS);
	assert(sum == precise);
}

static void
check_invalid(cublasHandle_t handle)
{
	const real value = 1;
	real sum = padding;
	int index = INVALID_INDEX;

	assert(AMAX(NULL, 1, &value, 1, &index) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(ASUM(NULL, 1, &value, 1, &sum) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(AMAX(handle, 1, &value, 1, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(ASUM(handle, 1, &value, 1, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(AMAX(handle, 1, NULL, 1, &index) == CUBLAS_STATUS_INVALID_VALUE);
	assert(ASUM(handle, 1, NULL, 1, &sum) == CUBLAS_STATUS_INVALID_VALUE);
	assert(AMAX(handle, INT_MAX, &value, INT_MAX, &index) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(ASUM(handle, INT_MAX, &value, INT_MAX, &sum) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(index == INVALID_INDEX);
	assert(sum == padding);
}

static void
check_empty(cublasHandle_t handle, int count, int stride)
{
	real sum = padding;
	int index = INVALID_INDEX;

	assert(AMAX(handle, count, NULL, stride, &index) == CUBLAS_STATUS_SUCCESS);
	assert(ASUM(handle, count, NULL, stride, &sum) == CUBLAS_STATUS_SUCCESS);
	assert(index == 0);
	assert(sum == 0.0);
}

int
main(void)
{
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	check_invalid(handle);
	check_valid(handle);
	check_empty(handle, 0, STRIDE);
	check_empty(handle, NEGATIVE_COUNT, STRIDE);
	check_empty(handle, COUNT, 0);
	check_empty(handle, COUNT, -STRIDE);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (0);
}
