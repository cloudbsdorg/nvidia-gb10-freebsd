/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_TRSM_MATH_H_
#define CUBLAS_TRSM_MATH_H_

#include <stdint.h>

#include "complex_f64_math.h"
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

/* A negative BLAS increment starts at the high end of the vector. */
static inline CB_TRSM_HD int64_t
trsm_rhs_offset(const struct cb_trsm_job *job, int rhs)
{
	const int64_t start = job->vector_stride < 0 ?
	    (1 - (int64_t)job->order) * job->vector_stride : 0;

	return ((int64_t)rhs * job->rhs_stride + start);
}

/* Recover the address of the matrix of a member: the table of the batch when
 * it has one, the single address otherwise.  A kernel takes the addresses as
 * parameters of their own, so that the compiler does not select between the
 * address of the copy inside the parameter and the address of the table: it
 * would read global memory at the offset of the parameter. */
static inline CB_TRSM_HD const void *
trsm_member_a(const struct cb_trsm_job *job, int member, const void *a,
    const void *array)
{
	if (!job->batch.pointer_arrays)
		return (a);
	if (job->type == CB_TRSM_F64)
		return (((const double *const *)array)[member]);
	if (job->type == CB_TRSM_C64)
		return (((const cuDoubleComplex *const *)array)[member]);
	return (((const cuComplex *const *)array)[member]);
}

static inline CB_TRSM_HD void *
trsm_member_b(const struct cb_trsm_job *job, int member, void *b,
    const void *array)
{
	if (!job->batch.pointer_arrays)
		return (b);
	if (job->type == CB_TRSM_F64)
		return (((double *const *)array)[member]);
	if (job->type == CB_TRSM_C64)
		return (((cuDoubleComplex *const *)array)[member]);
	return (((cuComplex *const *)array)[member]);
}

/* The factor of a solve: the address of the value in device memory, and the
 * value on the host as two doubles, the real part and the imaginary part.
 *
 * A kernel takes the factor as a parameter of its own, so that it never
 * selects between the address of the copy inside the parameter and the
 * address in device memory: such a kernel reads global memory at the offset
 * of the parameter, and the factor on the host is a wrong factor without a
 * message. */
struct cb_trsm_factor {
	const void *device;
	double re;
	double im;
};

/* The addresses of the matrices of a member: the single address, and the
 * table of the batch when it has one.  A kernel takes them as a parameter of
 * their own, so that the compiler does not select between the address of the
 * copy inside the parameter and the address of the table: it would read
 * global memory at the offset of the parameter. */
struct cb_trsm_members {
	const void *a_ptr;
	void *b_ptr;
	const void *a_array;
	const void *b_array;
};

/* The value of the factor on the host, as two doubles: the real part and
 * the imaginary part.  The union of the job holds the value in the type of
 * the operation, and the imaginary part of a real factor is zero. */
static inline CB_TRSM_HD void
trsm_alpha_host(const struct cb_trsm_job *job, const void *device,
    struct cb_trsm_factor *factor)
{
	factor->device = device;
	factor->re = 0.0;
	factor->im = 0.0;
	if (device != NULL)
		return;
	switch (job->type) {
	case CB_TRSM_F32:
	case CB_TRSM_F64:
		factor->re = job->alpha.real;
		break;
	case CB_TRSM_C32:
		factor->re = (double)job->alpha.complex_f32.x;
		factor->im = (double)job->alpha.complex_f32.y;
		break;
	case CB_TRSM_C64:
		factor->re = job->alpha.complex_f64.x;
		factor->im = job->alpha.complex_f64.y;
		break;
	}
}

/* The two real APIs share substitution while keeping their own precision.
 * Prefix entries already contain X; unread entries still contain B. */
#define CB_TRSM_REAL(SUFFIX, TYPE)                                             \
static inline CB_TRSM_HD void                                                  \
trsm_rhs_ ## SUFFIX(const struct cb_trsm_job *job, int rhs, int member,       \
    struct cb_trsm_factor factor, struct cb_trsm_members members)             \
{                                                                              \
	const TYPE alpha = factor.device != NULL ?                                   \
	    CB_SCALAR_LOAD(TYPE, factor.device) : (TYPE)factor.re;                          \
	const TYPE *a;                                                         \
	TYPE *b = (TYPE *)trsm_member_b(job, member, members.b_ptr,                  \
	    members.b_array) + trsm_rhs_offset(job, rhs);                            \
                                                                               \
	if (!job->unscaled_rhs && alpha == 0) {                                \
		for (int i = 0; i < job->order; i++)                           \
			b[(int64_t)i * job->vector_stride] = 0;                \
		return;                                                        \
	}                                                                      \
	a = (const TYPE *)trsm_member_a(job, member, members.a_ptr,                  \
	    members.a_array);                                                        \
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

#define CB_TRSM_COMPLEX(SUFFIX, TYPE, COMPONENT, IS_ZERO, PRODUCT,            \
    QUOTIENT)                                                                 \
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
trsm_rhs_ ## SUFFIX(const struct cb_trsm_job *job, int rhs, int member,       \
    struct cb_trsm_factor factor, struct cb_trsm_members members)             \
{                                                                             \
	const TYPE alpha = factor.device != NULL ?                                   \
	    CB_SCALAR_LOAD(TYPE, factor.device) :                                           \
	    (TYPE){ (COMPONENT)factor.re, (COMPONENT)factor.im };                    \
	const TYPE *a;                                                        \
	TYPE *b = (TYPE *)trsm_member_b(job, member, members.b_ptr,                  \
	    members.b_array) + trsm_rhs_offset(job, rhs);                            \
                                                                              \
	if (!job->unscaled_rhs && IS_ZERO(alpha)) {                            \
		const TYPE zero = {0.0f, 0.0f};                               \
                                                                              \
		for (int i = 0; i < job->order; i++)                          \
			b[(int64_t)i * job->vector_stride] = zero;            \
		return;                                                       \
	}                                                                     \
	a = (const TYPE *)trsm_member_a(job, member, members.a_ptr,                  \
	    members.a_array);                                                        \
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

CB_TRSM_COMPLEX(c32, cuComplex, float, cb_c32_zero, cb_c32_product,
    trsm_quotient)
CB_TRSM_COMPLEX(c64, cuDoubleComplex, double, trsm_c64_zero,
    trsm_c64_product, cb_c64_divide)
#undef CB_TRSM_COMPLEX

static inline CB_TRSM_HD void
cb_trsm_rhs_member(const struct cb_trsm_job *job, int rhs, int member,
    struct cb_trsm_factor factor, struct cb_trsm_members members)
{
	switch (job->type) {
	case CB_TRSM_F32:
		trsm_rhs_f32(job, rhs, member, factor, members);
		break;
	case CB_TRSM_F64:
		trsm_rhs_f64(job, rhs, member, factor, members);
		break;
	case CB_TRSM_C32:
		trsm_rhs_c32(job, rhs, member, factor, members);
		break;
	case CB_TRSM_C64:
		trsm_rhs_c64(job, rhs, member, factor, members);
		break;
	}
}

static inline CB_TRSM_HD void
cb_trsm_rhs(const struct cb_trsm_job *job, int rhs,
    struct cb_trsm_factor factor, struct cb_trsm_members members)
{
	cb_trsm_rhs_member(job, rhs, 0, factor, members);
}

#undef CB_TRSM_HD
#endif /* CUBLAS_TRSM_MATH_H_ */
