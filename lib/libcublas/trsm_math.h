/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_TRSM_MATH_H_
#define CUBLAS_TRSM_MATH_H_

#include <stdint.h>

#include "cublas_trsm.h"
#include "device/scalar_load.h"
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

/* Only FP64 and FP32 complex entry points pass pointer arrays. Recover
 * the declared pointer type when accessing each caller-owned table. */
static inline CB_TRSM_HD const void *
trsm_member_a(const struct cb_trsm_job *job, int member)
{
	if (!job->batch.pointer_arrays)
		return (job->a);
	if (job->type == CB_TRSM_F64)
		return (((const double *const *)job->batch.a_array)[member]);
	return (((const cuComplex *const *)job->batch.a_array)[member]);
}

static inline CB_TRSM_HD void *
trsm_member_b(const struct cb_trsm_job *job, int member)
{
	if (!job->batch.pointer_arrays)
		return (job->b);
	if (job->type == CB_TRSM_F64)
		return (((double *const *)job->batch.b_array)[member]);
	return (((cuComplex *const *)job->batch.b_array)[member]);
}

/* The two real APIs share substitution while keeping their own precision.
 * Prefix entries already contain X; unread entries still contain B. */
#define CB_TRSM_REAL(SUFFIX, TYPE)                                             \
static inline CB_TRSM_HD void                                                  \
trsm_rhs_ ## SUFFIX(const struct cb_trsm_job *job, int rhs, int member)        \
{                                                                              \
	const TYPE alpha = job->device_alpha != NULL ?                         \
	    CB_SCALAR_LOAD(TYPE, job->device_alpha) : (TYPE)job->alpha.real;          \
	const TYPE *a;                                                         \
	TYPE *b = (TYPE *)trsm_member_b(job, member) +                         \
	    (int64_t)rhs * job->rhs_stride;                                    \
                                                                               \
	if (alpha == 0) {                                                      \
		for (int i = 0; i < job->order; i++)                           \
			b[(int64_t)i * job->vector_stride] = 0;                \
		return;                                                        \
	}                                                                      \
	a = (const TYPE *)trsm_member_a(job, member);                          \
	for (int step = 0; step < job->order; step++) {                        \
		const int i = trsm_step(job, step);                            \
		TYPE *out = b + (int64_t)i * job->vector_stride;               \
		TYPE value = alpha * *out;                                     \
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

static inline CB_TRSM_HD cuComplex
trsm_coefficient(const struct cb_trsm_job *job, const cuComplex *a,
    int row, int col)
{
	cuComplex value = a[trsm_index(job, row, col)];

	if (job->conjugate)
		value.y = -value.y;
	return (value);
}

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

static inline CB_TRSM_HD void
trsm_rhs_c32(const struct cb_trsm_job *job, int rhs, int member)
{
	const cuComplex alpha = job->device_alpha != NULL ?
	    cb_scalar_complex_load(job->device_alpha) : job->alpha.complex_f32;
	const cuComplex *a;
	cuComplex *b = (cuComplex *)trsm_member_b(job, member) +
	    (int64_t)rhs * job->rhs_stride;

	if (cb_c32_zero(alpha)) {
		const cuComplex zero = {0.0f, 0.0f};

		for (int i = 0; i < job->order; i++)
			b[(int64_t)i * job->vector_stride] = zero;
		return;
	}
	a = (const cuComplex *)trsm_member_a(job, member);
	for (int step = 0; step < job->order; step++) {
		const int i = trsm_step(job, step);
		cuComplex *out = b + (int64_t)i * job->vector_stride;
		cuComplex value = cb_c32_product(alpha, *out);

		for (int prev = 0; prev < step; prev++) {
			const int j = trsm_step(job, prev);
			const cuComplex product = cb_c32_product(
			    trsm_coefficient(job, a, i, j),
			    b[(int64_t)j * job->vector_stride]);

			value.x -= product.x;
			value.y -= product.y;
		}
		if (!job->unit)
			value = trsm_quotient(value, trsm_coefficient(job, a, i, i));
		*out = value;
	}
}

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
	}
}

static inline CB_TRSM_HD void
cb_trsm_rhs(const struct cb_trsm_job *job, int rhs)
{
	cb_trsm_rhs_member(job, rhs, 0);
}

#undef CB_TRSM_HD
#endif /* CUBLAS_TRSM_MATH_H_ */
