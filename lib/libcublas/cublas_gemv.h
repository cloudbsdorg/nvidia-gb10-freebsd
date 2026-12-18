/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GEMV_H_
#define CUBLAS_GEMV_H_

#include <stdbool.h>
#include <stdint.h>

#include <cublas_v2.h>
#include "cuComplex.h"

enum cb_gemv_dtype {
	CB_GEMV_F32,
	CB_GEMV_F64,
	CB_GEMV_C32
};

union cb_gemv_scalar {
	float f32;
	double f64;
	cuComplex c32;
};

/* Validated matrix and vector offsets are in elements. The two matrix
 * strides apply to the output row and to the reduction index respectively. */
struct cb_gemv_job {
	const void *a;
	const void *x;
	void *y;
	const void *device_alpha;
	const void *device_beta;
	union cb_gemv_scalar alpha;
	union cb_gemv_scalar beta;
	cudaStream_t stream;
	int64_t x_start;
	int64_t y_start;
	int a_row_stride;
	int a_inner_stride;
	int incx;
	int incy;
	int outputs;
	int inner;
	enum cb_gemv_dtype dtype;
	bool conjugate;
};

#endif /* CUBLAS_GEMV_H_ */
