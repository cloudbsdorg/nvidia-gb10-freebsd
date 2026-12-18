/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_VECTOR_UPDATE_FIXTURE_H_
#define CB_VECTOR_UPDATE_FIXTURE_H_

#include <assert.h>
#include <float.h>
#include <string.h>

#include <cublas_v2.h>

#ifdef VECTOR_TEST_DOUBLE
typedef double real;
#define AXPY cublasDaxpy
#define COPY cublasDcopy
#define SCAL cublasDscal
#define AXPY_NAME "cublasDaxpy_v2"
#define COPY_NAME "cublasDcopy_v2"
#define SCAL_NAME "cublasDscal_v2"
#define REAL_EPSILON DBL_EPSILON
#else
typedef float real;
#define AXPY cublasSaxpy
#define COPY cublasScopy
#define SCAL cublasSscal
#define AXPY_NAME "cublasSaxpy_v2"
#define COPY_NAME "cublasScopy_v2"
#define SCAL_NAME "cublasSscal_v2"
#define REAL_EPSILON FLT_EPSILON
#endif

/* The logical vectors use every other slot of the allocation. */
enum {
	LENGTH = 3, STRIDE = 2,
	FIRST = 0, MIDDLE = STRIDE, LAST = (LENGTH - 1) * STRIDE,
	STORAGE = LAST + 1
};

#define PAD_VALUE (-999.0)
static const real vector_x[STORAGE] = {
	[FIRST] = 1, [1] = PAD_VALUE, [MIDDLE] = -2,
	[MIDDLE + 1] = PAD_VALUE, [LAST] = 3
};
static const real vector_y[STORAGE] = {
	[FIRST] = 1, [1] = PAD_VALUE, [MIDDLE] = 2,
	[MIDDLE + 1] = PAD_VALUE, [LAST] = 4
};
static const real factor = -(1 + REAL_EPSILON);

static inline void
expect_storage(const real *result, const real *expected)
{
	assert(memcmp(result, expected, sizeof(vector_x)) == 0);
}

#endif /* CB_VECTOR_UPDATE_FIXTURE_H_ */
