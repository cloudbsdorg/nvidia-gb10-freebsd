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

/* Keep the global load separate from the by-value parameter. Otherwise
 * LLVM can select a mixed local/global pointer before loading the scalar. */
#if defined(__CUDA_ARCH__) && defined(CB_SCALAR_PTX)
static inline __device__ float
cb_gemv_load(const float *ptr)
{
	float value;
	asm("ld.global.f32 %0, [%1];" : "=f"(value) : "l"(ptr) : "memory");
	return (value);
}

static inline __device__ double
cb_gemv_load(const double *ptr)
{
	double value;
	asm("ld.global.f64 %0, [%1];" : "=d"(value) : "l"(ptr) : "memory");
	return (value);
}

#define CB_GEMV_LOAD(TYPE, ptr) cb_gemv_load((const TYPE *)(ptr))
static inline __device__ cuComplex
cb_gemv_complex_load(const void *ptr)
{
	const cuComplex *p = (const cuComplex *)ptr;
	return (cuComplex{cb_gemv_load(&p->x), cb_gemv_load(&p->y)});
}
#else
#define CB_GEMV_LOAD(TYPE, ptr) (*(const TYPE *)(ptr))
#define cb_gemv_complex_load(ptr) CB_GEMV_LOAD(cuComplex, ptr)
#endif

/* Both real types use the same cell arithmetic in their own precision. */
#define CB_GEMV_REAL_CELL(SUFFIX, TYPE)                                       \
static CB_GEMV_HD inline void                                                \
gemv_cell_ ## SUFFIX(const struct cb_gemv_job *job, int row)                   \
{                                                                            \
	const TYPE alpha = job->device_alpha != NULL ?                        \
	    CB_GEMV_LOAD(TYPE, job->device_alpha) : job->alpha.SUFFIX;             \
	const TYPE beta = job->device_beta != NULL ?                          \
	    CB_GEMV_LOAD(TYPE, job->device_beta) : job->beta.SUFFIX;                \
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

static CB_GEMV_HD inline cuComplex
gemv_complex_product(cuComplex a, cuComplex b)
{
	const cuComplex product = {
		a.x * b.x - a.y * b.y,
		a.x * b.y + a.y * b.x
	};

	return (product);
}

static CB_GEMV_HD inline void
gemv_cell_c32(const struct cb_gemv_job *job, int row)
{
	const cuComplex alpha = job->device_alpha != NULL ?
	    cb_gemv_complex_load(job->device_alpha) : job->alpha.c32;
	const cuComplex beta = job->device_beta != NULL ?
	    cb_gemv_complex_load(job->device_beta) : job->beta.c32;
	const cuComplex *a = (const cuComplex *)job->a;
	const cuComplex *x = (const cuComplex *)job->x;
	cuComplex *y = (cuComplex *)job->y;
	const int64_t y_index = job->y_start + (int64_t)row * job->incy;
	const int64_t a_start = (int64_t)row * job->a_row_stride;
	const bool alpha_zero = alpha.x == 0 && alpha.y == 0;
	cuComplex sum = {0, 0};

	if (alpha_zero && beta.x == 1 && beta.y == 0)
		return;
	if (!alpha_zero) {
		for (int i = 0; i < job->inner; i++) {
			cuComplex matrix = a[a_start + (int64_t)i *
			    job->a_inner_stride];
			cuComplex product;

			if (job->conjugate)
				matrix.y = -matrix.y;
			product = gemv_complex_product(matrix,
			    x[job->x_start + (int64_t)i * job->incx]);
			sum.x += product.x;
			sum.y += product.y;
		}
		sum = gemv_complex_product(alpha, sum);
	}
	if (beta.x != 0 || beta.y != 0) {
		const cuComplex old = gemv_complex_product(beta, y[y_index]);

		sum.x += old.x;
		sum.y += old.y;
	}
	y[y_index] = sum;
}

/* Select the member from its device table or its signed byte displacement. */
static CB_GEMV_HD inline void
cb_gemv_batch_member(struct cb_gemv_job *job, int member)
{
	if (job->batch.form == CB_GEMV_POINTERS) {
		job->a = job->batch.a_array[member];
		job->x = job->batch.x_array[member];
		job->y = job->batch.y_array[member];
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
	}
}

#undef CB_GEMV_HD
#endif /* CUBLAS_GEMV_MATH_H_ */
