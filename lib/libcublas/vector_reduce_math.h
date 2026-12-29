/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_VECTOR_REDUCE_MATH_H_
#define CB_VECTOR_REDUCE_MATH_H_

#include <stddef.h>

#include "vector_value.h"

#ifdef __CUDACC__
#define CB_REDUCE_HD __host__ __device__
#else
#define CB_REDUCE_HD
#endif

enum cb_reduce_op {
	CB_REDUCE_AMAX, CB_REDUCE_ASUM, CB_REDUCE_DOT, CB_REDUCE_NORM,
	CB_REDUCE_AMIN
};
enum cb_reduce_type { CB_REDUCE_FLOAT, CB_REDUCE_DOUBLE };

struct cb_reduce_job {
	const void *x, *y;
	int n, incx, incy;
	enum cb_reduce_op op;
	enum cb_reduce_type type;
	bool extended;
	bool conjugate_x;
	cudaDataType_t input, output;
};

union cb_reduce_result {
	int index;
	float f32;
	double f64;
	struct cb_vector_value pair;
};

static inline CB_REDUCE_HD bool
cb_reduce_index_result(const struct cb_reduce_job *job)
{
	return (job->op == CB_REDUCE_AMAX || job->op == CB_REDUCE_AMIN);
}

/* Accumulate each complex magnitude and compare in its component precision. */
#define CB_ABS_REDUCTIONS(SUFFIX, TYPE, ABS)                             \
	static inline CB_REDUCE_HD TYPE                                 \
	cb_reduce_magnitude_##SUFFIX(const struct cb_reduce_job *job,   \
	    size_t at)                                                 \
	{                                                               \
		if (job->extended) {                                   \
			const struct cb_vector_value value =           \
			    cb_vector_value_at(job->x, job->input, at); \
			return (ABS((TYPE)value.re) + ABS((TYPE)value.im)); \
		}                                                      \
		return (ABS(((const TYPE *)job->x)[at]));              \
	}                                                               \
	static inline CB_REDUCE_HD int                                  \
	cb_reduce_extremum_##SUFFIX(const struct cb_reduce_job *job)        \
	{                                                               \
		if (job->n == 0)                                       \
			return (0);                                     \
		const size_t stride = (size_t)job->incx;                \
		const bool minimum = job->op == CB_REDUCE_AMIN;        \
		TYPE best_magnitude = cb_reduce_magnitude_##SUFFIX(job, 0); \
		int best = 1;                                          \
		for (int i = 1; i < job->n; i++) {                      \
			const TYPE magnitude = cb_reduce_magnitude_##SUFFIX(job, \
			    (size_t)i * stride);                       \
			if (minimum ? magnitude < best_magnitude :     \
			    magnitude > best_magnitude) {              \
				best_magnitude = magnitude;                   \
				best = i + 1;                          \
			}                                              \
		}                                                      \
		return (best);                                         \
	}                                                               \
	static inline CB_REDUCE_HD TYPE                                 \
	cb_reduce_asum_##SUFFIX(const struct cb_reduce_job *job)        \
	{                                                               \
		const size_t stride = (size_t)job->incx;                \
		TYPE sum = 0;                                          \
		for (int i = 0; i < job->n; i++)                        \
			sum += cb_reduce_magnitude_##SUFFIX(job, (size_t)i * stride); \
		return (sum);                                          \
	}

CB_ABS_REDUCTIONS(f32, float, __builtin_fabsf)
CB_ABS_REDUCTIONS(f64, double, __builtin_fabs)

#if defined(__CUDA_ARCH__) && defined(CB_SCALAR_PTX)
#include "device/norm_root.h"
#define CB_SQRT_F32 cb_norm_root_f32
#define CB_SQRT_F64 cb_norm_root_f64
#elif defined(__CUDA_ARCH__)
#define CB_SQRT_F32 __nvvm_sqrt_rn_f
#define CB_SQRT_F64 __nvvm_sqrt_rn_d
#else
#define CB_SQRT_F32 __builtin_sqrtf
#define CB_SQRT_F64 __builtin_sqrt
#endif

static inline CB_REDUCE_HD ptrdiff_t
cb_dot_first(int n, ptrdiff_t stride)
{
	return (stride < 0 ? ((ptrdiff_t)1 - n) * stride : 0);
}

static inline CB_REDUCE_HD float
cb_norm_ratio_f32(float small, float large)
{
	return (small / large);
}

static inline CB_REDUCE_HD double
cb_norm_ratio_f64(double small, double large)
{
#if defined(__CUDA_ARCH__) && defined(CB_SCALAR_PTX)
	const double factor = cb_norm_division_scale(large);

	return ((small * factor) / (large * factor));
#else
	return (small / large);
#endif
}

/* Share scaled sum-of-squares between typed and Ex norms. */
#define CB_NORM_COMPONENT(SUFFIX, TYPE, ABS)                                \
	static inline CB_REDUCE_HD bool                                     \
	cb_norm_add_##SUFFIX(TYPE input, TYPE *scale, TYPE *sumsq)           \
	{                                                                    \
		const TYPE value = ABS(input);                               \
		if (__builtin_isnan(value)) {                               \
			*scale = value;                                     \
			return (false);                                     \
		}                                                            \
		if (__builtin_isinf(value)) {                               \
			*scale = value;                                     \
		} else if (*scale < value) {                                \
			const TYPE ratio = cb_norm_ratio_##SUFFIX(*scale, value); \
			*sumsq = 1 + *sumsq * ratio * ratio;                 \
			*scale = value;                                     \
		} else if (value != 0) {                                    \
			const TYPE ratio = cb_norm_ratio_##SUFFIX(value, *scale); \
			*sumsq += ratio * ratio;                            \
		}                                                            \
		return (true);                                              \
	}

CB_NORM_COMPONENT(f32, float, __builtin_fabsf)
CB_NORM_COMPONENT(f64, double, __builtin_fabs)

/* Each signed dot stride starts at the first logical element. */
#define CB_DOT_NORM(SUFFIX, TYPE, SQRT)                                  \
	static inline CB_REDUCE_HD TYPE                                       \
	cb_reduce_dot_##SUFFIX(const struct cb_reduce_job *job)                \
	{                                                                      \
		const TYPE *x = (const TYPE *)job->x;                           \
		const TYPE *y = (const TYPE *)job->y;                           \
		const ptrdiff_t sx = job->incx, sy = job->incy;                 \
		const ptrdiff_t first_x = cb_dot_first(job->n, sx);             \
		const ptrdiff_t first_y = cb_dot_first(job->n, sy);             \
		TYPE sum = 0;                                                  \
		for (int i = 0; i < job->n; i++)                               \
			sum += x[first_x + i * sx] * y[first_y + i * sy]; \
		return (sum);                                                 \
	}                                                                      \
	static inline CB_REDUCE_HD TYPE                                       \
	cb_reduce_norm_##SUFFIX(const TYPE *x, int n, size_t stride)            \
	{                                                                      \
		TYPE scale = 0, sumsq = 1;                                    \
		for (int i = 0; i < n; i++)                                    \
			if (!cb_norm_add_##SUFFIX(x[(size_t)i * stride],       \
			    &scale, &sumsq))                                   \
				return (scale);                                \
		return (scale * SQRT(sumsq));                                 \
	}                                                                      \
	static inline CB_REDUCE_HD TYPE                                       \
	cb_reduce_scalar_##SUFFIX(const struct cb_reduce_job *job)             \
	{                                                                      \
		const TYPE *x = (const TYPE *)job->x;                           \
		const size_t stride = (size_t)job->incx;                       \
		if (job->op == CB_REDUCE_DOT)                                 \
			return (cb_reduce_dot_##SUFFIX(job));                  \
		if (job->op == CB_REDUCE_NORM)                                \
			return (cb_reduce_norm_##SUFFIX(x, job->n, stride));   \
		return (cb_reduce_asum_##SUFFIX(job));            \
	}

CB_DOT_NORM(f32, float, CB_SQRT_F32)
CB_DOT_NORM(f64, double, CB_SQRT_F64)

static inline CB_REDUCE_HD struct cb_vector_value
cb_reduce_dot_ex(const struct cb_reduce_job *job)
{
	const ptrdiff_t sx = job->incx, sy = job->incy;
	const ptrdiff_t first_x = cb_dot_first(job->n, sx);
	const ptrdiff_t first_y = cb_dot_first(job->n, sy);
	struct cb_vector_value sum = {0, 0};

	for (int i = 0; i < job->n; i++) {
		struct cb_vector_value x = cb_vector_value_at(job->x,
		    job->input, first_x + i * sx);
		const struct cb_vector_value y = cb_vector_value_at(job->y,
		    job->input, first_y + i * sy);

		if (job->conjugate_x)
			x.im = -x.im;
		sum = cb_vector_madd(x, y, sum, job->input);
	}
	return (sum);
}

/* Apply the same stable norm update to each component without dropping
 * the imaginary component or narrowing the accumulator. */
#define CB_NORM_EX(SUFFIX, TYPE, SQRT)                                 \
	static inline CB_REDUCE_HD TYPE                                \
	cb_reduce_norm_ex_##SUFFIX(const struct cb_reduce_job *job)     \
	{                                                               \
		TYPE scale = 0, sumsq = 1;                             \
		for (int i = 0; i < job->n; i++) {                     \
			const struct cb_vector_value value =          \
			    cb_vector_value_at(job->x, job->input,    \
			    (int64_t)i * job->incx);                    \
			if (!cb_norm_add_##SUFFIX((TYPE)value.re,      \
			    &scale, &sumsq) ||                          \
			    (cb_vector_complex(job->input) &&          \
			    !cb_norm_add_##SUFFIX((TYPE)value.im,       \
			    &scale, &sumsq)))                           \
				return (scale);                        \
		}                                                       \
		return (scale * SQRT(sumsq));                          \
	}

CB_NORM_EX(f32, float, CB_SQRT_F32)
CB_NORM_EX(f64, double, CB_SQRT_F64)

static inline CB_REDUCE_HD void
cb_reduce_cell_ex(const struct cb_reduce_job *job, void *result)
{
	struct cb_vector_value value = {0, 0};

	if (job->op == CB_REDUCE_DOT)
		value = cb_reduce_dot_ex(job);
	else if (job->op == CB_REDUCE_ASUM)
		value.re = cb_vector_wide(job->input) ?
		    cb_reduce_asum_f64(job) : cb_reduce_asum_f32(job);
	else if (cb_vector_wide(job->input))
		value.re = cb_reduce_norm_ex_f64(job);
	else
		value.re = cb_reduce_norm_ex_f32(job);
	cb_vector_store_at(result, job->output, 0, value);
}

static inline CB_REDUCE_HD void
cb_reduce_cell(const struct cb_reduce_job *job, void *result)
{
	if (cb_reduce_index_result(job)) {
		const bool wide = job->extended ? cb_vector_wide(job->input) :
		    job->type == CB_REDUCE_DOUBLE;

		*(int *)result = wide ? cb_reduce_extremum_f64(job) : cb_reduce_extremum_f32(job);
	} else if (job->extended) {
		cb_reduce_cell_ex(job, result);
	} else if (job->type == CB_REDUCE_DOUBLE) {
		*(double *)result = cb_reduce_scalar_f64(job);
	} else {
		*(float *)result = cb_reduce_scalar_f32(job);
	}
}

#undef CB_NORM_EX
#undef CB_NORM_COMPONENT
#undef CB_DOT_NORM
#undef CB_SQRT_F32
#undef CB_SQRT_F64
#undef CB_ABS_REDUCTIONS
#undef CB_REDUCE_HD
#endif
