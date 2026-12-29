/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GEMV_MATH_H_
#define CUBLAS_GEMV_MATH_H_

#include "cublas_gemv.h"

#ifdef __CUDACC__
#define CB_GEMV_HD __host__ __device__
#else
#define CB_GEMV_HD
#endif

#include "device/scalar_load.h"

/* Both real types use the same cell arithmetic in their own precision. */
#define CB_GEMV_REAL_CELL(SUFFIX, TYPE)                                       \
static CB_GEMV_HD inline void                                                \
gemv_cell_ ## SUFFIX(const struct cb_gemv_job *job, int row)                   \
{                                                                            \
	const TYPE alpha = job->device_alpha != NULL ?                        \
	    CB_SCALAR_LOAD(TYPE, job->device_alpha) : job->alpha.SUFFIX;             \
	const TYPE beta = job->device_beta != NULL ?                          \
	    CB_SCALAR_LOAD(TYPE, job->device_beta) : job->beta.SUFFIX;                \
	const TYPE *a = (const TYPE *)job->a;                                 \
	const TYPE *x = (const TYPE *)job->x;                                 \
	TYPE *y = (TYPE *)job->y;                                             \
	const int64_t y_index = job->y_start + (int64_t)row * job->incy;       \
	const int64_t a_start = (int64_t)row * job->a_row_stride;              \
	TYPE sum = 0;                                                        \
                                                                             \
	if (alpha == 0 && beta == 1)                                         \
		return;                                                      \
	if (alpha != 0) {                                                    \
		for (int i = 0; i < job->inner; i++)                          \
			sum += a[a_start + (int64_t)i * job->a_inner_stride] * \
			    x[job->x_start + (int64_t)i * job->incx];         \
		sum *= alpha;                                                \
	}                                                                    \
	if (beta != 0)                                                       \
		sum += beta * y[y_index];                                    \
	y[y_index] = sum;                                                    \
}

CB_GEMV_REAL_CELL(f32, float)
CB_GEMV_REAL_CELL(f64, double)
#undef CB_GEMV_REAL_CELL

/* Complex GEMV shares the reduction order and conjugation at both widths. */
#define CB_GEMV_COMPLEX_CELL(SUFFIX, TYPE, PRODUCT)                           \
static CB_GEMV_HD inline TYPE                                                 \
PRODUCT(TYPE a, TYPE b)                                                       \
{                                                                             \
	const TYPE product = {                                                \
		a.x * b.x - a.y * b.y,                                        \
		a.x * b.y + a.y * b.x                                         \
	};                                                                    \
                                                                              \
	return (product);                                                     \
}                                                                             \
                                                                              \
static CB_GEMV_HD inline void                                                 \
gemv_cell_ ## SUFFIX(const struct cb_gemv_job *job, int row)                  \
{                                                                             \
	const TYPE alpha = job->device_alpha != NULL ?                        \
	    CB_SCALAR_LOAD(TYPE, job->device_alpha) : job->alpha.SUFFIX;      \
	const TYPE beta = job->device_beta != NULL ?                          \
	    CB_SCALAR_LOAD(TYPE, job->device_beta) : job->beta.SUFFIX;        \
	const TYPE *a = (const TYPE *)job->a;                                 \
	const TYPE *x = (const TYPE *)job->x;                                 \
	TYPE *y = (TYPE *)job->y;                                             \
	const int64_t y_index = job->y_start + (int64_t)row * job->incy;      \
	const int64_t a_start = (int64_t)row * job->a_row_stride;             \
	const bool alpha_zero = alpha.x == 0 && alpha.y == 0;                 \
	TYPE sum = {0, 0};                                                    \
                                                                              \
	if (alpha_zero && beta.x == 1 && beta.y == 0)                         \
		return;                                                       \
	if (!alpha_zero) {                                                    \
		for (int i = 0; i < job->inner; i++) {                        \
			TYPE matrix = a[a_start + (int64_t)i *                \
			    job->a_inner_stride];                             \
			TYPE product;                                         \
                                                                              \
			if (job->conjugate)                                   \
				matrix.y = -matrix.y;                         \
			product = PRODUCT(matrix,                             \
			    x[job->x_start + (int64_t)i * job->incx]);        \
			sum.x += product.x;                                   \
			sum.y += product.y;                                   \
		}                                                             \
		sum = PRODUCT(alpha, sum);                                    \
	}                                                                     \
	if (beta.x != 0 || beta.y != 0) {                                     \
		const TYPE old = PRODUCT(beta, y[y_index]);                   \
                                                                              \
		sum.x += old.x;                                               \
		sum.y += old.y;                                               \
	}                                                                     \
	y[y_index] = sum;                                                     \
}

CB_GEMV_COMPLEX_CELL(c32, cuComplex, gemv_product_c32)
CB_GEMV_COMPLEX_CELL(c64, cuDoubleComplex, gemv_product_c64)
#undef CB_GEMV_COMPLEX_CELL

#define CB_GEMV_BIND_MEMBER(job, member, TYPE) do { \
	(job)->a = ((const TYPE *const *)(job)->batch.a_array)[member]; \
	(job)->x = ((const TYPE *const *)(job)->batch.x_array)[member]; \
	(job)->y = ((TYPE *const *)(job)->batch.y_array)[member]; \
} while (0)

static CB_GEMV_HD inline void
cb_gemv_pointer_member(struct cb_gemv_job *job, int member)
{
	switch (job->dtype) {
	case CB_GEMV_F32:
		CB_GEMV_BIND_MEMBER(job, member, float);
		break;
	case CB_GEMV_F64:
		CB_GEMV_BIND_MEMBER(job, member, double);
		break;
	case CB_GEMV_C32:
		CB_GEMV_BIND_MEMBER(job, member, cuComplex);
		break;
	case CB_GEMV_C64:
		CB_GEMV_BIND_MEMBER(job, member, cuDoubleComplex);
		break;
	}
}

#undef CB_GEMV_BIND_MEMBER

/* Select the member from its device table or its signed byte displacement. */
static CB_GEMV_HD inline void
cb_gemv_batch_member(struct cb_gemv_job *job, int member)
{
	if (job->batch.form == CB_GEMV_POINTERS) {
		cb_gemv_pointer_member(job, member);
	} else if (job->batch.form == CB_GEMV_STRIDED) {
		job->a = (const char *)job->a + member * job->batch.stride_a;
		job->x = (const char *)job->x + member * job->batch.stride_x;
		job->y = (char *)job->y + member * job->batch.stride_y;
	}
}

static CB_GEMV_HD inline void
cb_gemv_cell(const struct cb_gemv_job *job, int row)
{
	switch (job->dtype) {
	case CB_GEMV_F32:
		gemv_cell_f32(job, row);
		break;
	case CB_GEMV_F64:
		gemv_cell_f64(job, row);
		break;
	case CB_GEMV_C32:
		gemv_cell_c32(job, row);
		break;
	case CB_GEMV_C64:
		gemv_cell_c64(job, row);
		break;
	}
}

#undef CB_GEMV_HD
#endif /* CUBLAS_GEMV_MATH_H_ */
