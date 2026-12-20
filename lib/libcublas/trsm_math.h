/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_TRSM_MATH_H_
#define CUBLAS_TRSM_MATH_H_

#include <stdint.h>

#include "complex_f64_math.h"
#include "cublas_trsm.h"
#include "gemm_math.h"

#ifdef __CUDACC__
#define CB_TRSM_HD __host__ __device__
#else
#define CB_TRSM_HD
#endif

/* A right-side solve uses the transpose of the effective coefficient matrix. */
static inline CB_TRSM_HD int64_t
trsm_index(const struct cb_trsm_job *job, int row, int col)
{
	if (job->a_transposed)
		return ((int64_t)row * job->lda + col);
	return ((int64_t)col * job->lda + row);
}

static inline CB_TRSM_HD int
trsm_step(const struct cb_trsm_job *job, int step)
{
	return (job->forward ? step : job->order - 1 - step);
}

/* A negative BLAS increment starts at the high end of the vector. */
static inline CB_TRSM_HD int64_t
trsm_rhs_offset(const struct cb_trsm_job *job, int rhs)
{
	const int64_t start = job->vector_stride < 0 ?
	    (1 - (int64_t)job->order) * job->vector_stride : 0;

	return ((int64_t)rhs * job->rhs_stride + start);
}

/* Recover the declared pointer type when accessing each caller-owned table. */
static inline CB_TRSM_HD const void *
trsm_member_a(const struct cb_trsm_job *job, int member)
{
	if (!job->batch.pointer_arrays)
		return (job->a);
	if (job->type == CB_TRSM_F64)
		return (((const double *const *)job->batch.a_array)[member]);
	if (job->type == CB_TRSM_C64)
		return (((const cuDoubleComplex *const *)job->batch.a_array)[member]);
	return (((const cuComplex *const *)job->batch.a_array)[member]);
}

static inline CB_TRSM_HD void *
trsm_member_b(const struct cb_trsm_job *job, int member)
{
	if (!job->batch.pointer_arrays)
		return (job->b);
	if (job->type == CB_TRSM_F64)
		return (((double *const *)job->batch.b_array)[member]);
	if (job->type == CB_TRSM_C64)
		return (((cuDoubleComplex *const *)job->batch.b_array)[member]);
	return (((cuComplex *const *)job->batch.b_array)[member]);
}

/* The two real APIs share substitution while keeping their own precision.
 * Prefix entries already contain X; unread entries still contain B. */
#define CB_TRSM_REAL(SUFFIX, TYPE)                                             \
static inline CB_TRSM_HD void                                                  \
trsm_rhs_ ## SUFFIX(const struct cb_trsm_job *job, int rhs, int member)        \
{                                                                              \
	const TYPE alpha = job->device_alpha != NULL ?                         \
	    *(const TYPE *)job->device_alpha : (TYPE)job->alpha.real;          \
	const TYPE *a;                                                         \
	TYPE *b = (TYPE *)trsm_member_b(job, member) +                         \
	    trsm_rhs_offset(job, rhs);                                         \
                                                                               \
	if (!job->unscaled_rhs && alpha == 0) {                                \
		for (int i = 0; i < job->order; i++)                           \
			b[(int64_t)i * job->vector_stride] = 0;                \
		return;                                                        \
	}                                                                      \
	a = (const TYPE *)trsm_member_a(job, member);                          \
	for (int step = 0; step < job->order; step++) {                        \
		const int i = trsm_step(job, step);                            \
		TYPE *out = b + (int64_t)i * job->vector_stride;               \
		TYPE value = job->unscaled_rhs ? *out : alpha * *out;          \
                                                                               \
		for (int prev = 0; prev < step; prev++) {                      \
			const int j = trsm_step(job, prev);                    \
                                                                               \
			value -= a[trsm_index(job, i, j)] *                    \
			    b[(int64_t)j * job->vector_stride];                \
		}                                                              \
		if (!job->unit)                                                \
			value /= a[trsm_index(job, i, i)];                     \
		*out = value;                                                  \
	}                                                                      \
}

CB_TRSM_REAL(f32, float)
CB_TRSM_REAL(f64, double)
#undef CB_TRSM_REAL

/* Squaring even the smallest or largest finite FP32 diagonal is safe in
 * FP64. Divide at that width so the FP32 complex quotient can round back
 * without spurious zeros or infinities from the intermediate squares. */
static inline CB_TRSM_HD cuComplex
trsm_quotient(cuComplex numerator, cuComplex denominator)
{
	const double a = numerator.x, b = numerator.y;
	const double c = denominator.x, d = denominator.y;
	const double squared = c * c + d * d;
	const cuComplex quotient = {
		(float)((a * c + b * d) / squared),
		(float)((b * c - a * d) / squared)
	};

	return (quotient);
}

static inline CB_TRSM_HD bool
trsm_c64_zero(cuDoubleComplex value)
{
	return (value.x == 0.0 && value.y == 0.0);
}

static inline CB_TRSM_HD cuDoubleComplex
trsm_c64_product(cuDoubleComplex lhs, cuDoubleComplex rhs)
{
	const cuDoubleComplex out = {
		lhs.x * rhs.x - lhs.y * rhs.y,
		lhs.x * rhs.y + lhs.y * rhs.x
	};

	return (out);
}

#define CB_TRSM_COMPLEX(SUFFIX, TYPE, FIELD, IS_ZERO, PRODUCT, QUOTIENT)      \
static inline CB_TRSM_HD TYPE                                                 \
trsm_coefficient_ ## SUFFIX(const struct cb_trsm_job *job, const TYPE *a,     \
    int row, int col)                                                         \
{                                                                             \
	TYPE value = a[trsm_index(job, row, col)];                            \
                                                                              \
	if (job->conjugate)                                                   \
		value.y = -value.y;                                           \
	return (value);                                                       \
}                                                                             \
                                                                              \
static inline CB_TRSM_HD void                                                 \
trsm_rhs_ ## SUFFIX(const struct cb_trsm_job *job, int rhs, int member)       \
{                                                                             \
	const TYPE alpha = job->device_alpha != NULL ?                        \
	    *(const TYPE *)job->device_alpha : job->alpha.FIELD;              \
	const TYPE *a;                                                        \
	TYPE *b = (TYPE *)trsm_member_b(job, member) +                        \
	    trsm_rhs_offset(job, rhs);                                         \
                                                                              \
	if (!job->unscaled_rhs && IS_ZERO(alpha)) {                            \
		const TYPE zero = {0.0f, 0.0f};                               \
                                                                              \
		for (int i = 0; i < job->order; i++)                          \
			b[(int64_t)i * job->vector_stride] = zero;            \
		return;                                                       \
	}                                                                     \
	a = (const TYPE *)trsm_member_a(job, member);                         \
	for (int step = 0; step < job->order; step++) {                       \
		const int i = trsm_step(job, step);                           \
		TYPE *out = b + (int64_t)i * job->vector_stride;              \
		TYPE value = job->unscaled_rhs ? *out : PRODUCT(alpha, *out);  \
                                                                              \
		for (int prev = 0; prev < step; prev++) {                     \
			const int j = trsm_step(job, prev);                   \
			const TYPE product = PRODUCT(                         \
			    trsm_coefficient_ ## SUFFIX(job, a, i, j),        \
			    b[(int64_t)j * job->vector_stride]);              \
                                                                              \
			value.x -= product.x;                                 \
			value.y -= product.y;                                 \
		}                                                             \
		if (!job->unit)                                               \
			value = QUOTIENT(value, trsm_coefficient_ ## SUFFIX(job, a, i, i));\
		*out = value;                                                 \
	}                                                                     \
}

CB_TRSM_COMPLEX(c32, cuComplex, complex_f32, cb_c32_zero, cb_c32_product,
    trsm_quotient)
CB_TRSM_COMPLEX(c64, cuDoubleComplex, complex_f64, trsm_c64_zero,
    trsm_c64_product, cb_c64_divide)
#undef CB_TRSM_COMPLEX

static inline CB_TRSM_HD void
cb_trsm_rhs_member(const struct cb_trsm_job *job, int rhs, int member)
{
	switch (job->type) {
	case CB_TRSM_F32:
		trsm_rhs_f32(job, rhs, member);
		break;
	case CB_TRSM_F64:
		trsm_rhs_f64(job, rhs, member);
		break;
	case CB_TRSM_C32:
		trsm_rhs_c32(job, rhs, member);
		break;
	case CB_TRSM_C64:
		trsm_rhs_c64(job, rhs, member);
		break;
	}
}

static inline CB_TRSM_HD void
cb_trsm_rhs(const struct cb_trsm_job *job, int rhs)
{
	cb_trsm_rhs_member(job, rhs, 0);
}

#undef CB_TRSM_HD
#endif /* CUBLAS_TRSM_MATH_H_ */
