/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_TRSM_H_
#define CUBLAS_TRSM_H_

#include <stdbool.h>
#include <stdint.h>

#include <cublas_v2.h>

#include "../cuda-native/sdk/include/cuComplex.h"

enum cb_trsm_type {
	CB_TRSM_F32,
	CB_TRSM_F64,
	CB_TRSM_C32,
	CB_TRSM_C64
};

union cb_trsm_scalar {
	cuDoubleComplex complex_f64;
	double real;
	cuComplex complex_f32;
};

struct cb_trsm_batch {
	const void *a_array;
	const void *b_array;
	int count;
	uint32_t pointer_arrays;
};

/* Each lane solves one independent right-hand side. A row of B becomes a
 * strided vector for a right-side solve, and a column is contiguous. */
struct cb_trsm_job {
	const void *a;
	void *b;
	const void *device_alpha;
	union cb_trsm_scalar alpha;
	cudaStream_t stream;
	int lda;
	int order;
	int rhs_count;
	int rhs_stride;
	int vector_stride;
	enum cb_trsm_type type;
	bool a_transposed;
	bool conjugate;
	bool forward;
	bool unit;
	bool unscaled_rhs;	/* TRSV takes no alpha argument. */
	struct cb_trsm_batch batch;
};

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_trsm(const struct cb_trsm_job *job);
cublasStatus_t cb_device_trmv(const struct cb_trsm_job *job);
#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_TRSM_H_ */
