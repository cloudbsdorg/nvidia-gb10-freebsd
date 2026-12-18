/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_VECTOR_REDUCE_MATH_H_
#define CB_VECTOR_REDUCE_MATH_H_

#include <stddef.h>

#ifdef __CUDACC__
#define CB_REDUCE_HD __host__ __device__
#else
#define CB_REDUCE_HD
#endif

enum cb_reduce_op {
	CB_REDUCE_AMAX, CB_REDUCE_ASUM, CB_REDUCE_DOT, CB_REDUCE_NORM
};
enum cb_reduce_type { CB_REDUCE_FLOAT, CB_REDUCE_DOUBLE };

struct cb_reduce_job {
	const void *x, *y;
	int n, incx, incy;
	enum cb_reduce_op op;
	enum cb_reduce_type type;
};

union cb_reduce_result {
	int index;
	float f32;
	double f64;
};

/* Instantiate in each scalar precision so FP64 never narrows to float and
 * FP32 sums use FP32 accumulation. Strict comparison keeps the first tie.
 */
#define CB_ABS_REDUCTIONS(SUFFIX, TYPE, ABS)                                     \
	static inline CB_REDUCE_HD int                                           \
	cb_reduce_amax_##SUFFIX(const TYPE *x, int n, size_t stride)               \
	{                                                                        \
		if (n == 0)                                                      \
			return (0);                                               \
		TYPE maximum = ABS(x[0]);                                        \
		int best = 1;                                                    \
		for (int i = 1; i < n; i++) {                                     \
			const TYPE abs_value = ABS(x[(size_t)i * stride]);       \
			if (abs_value > maximum) {                               \
				maximum = abs_value;                            \
				best = i + 1;                                   \
			}                                                        \
		}                                                                \
		return (best);                                                   \
	}                                                                        \
	static inline CB_REDUCE_HD TYPE                                          \
	cb_reduce_asum_##SUFFIX(const TYPE *x, int n, size_t stride)               \
	{                                                                        \
		TYPE sum = 0;                                                    \
		for (int i = 0; i < n; i++)                                       \
			sum += ABS(x[(size_t)i * stride]);                        \
		return (sum);                                                    \
	}

CB_ABS_REDUCTIONS(f32, float, __builtin_fabsf)
CB_ABS_REDUCTIONS(f64, double, __builtin_fabs)

#ifdef __CUDA_ARCH__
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

/* Use the first logical element of each vector, including reversed storage.
 * The norm rescales its partial sum when it finds a larger magnitude.
 */
#define CB_DOT_NORM(SUFFIX, TYPE, ABS, SQRT)                              \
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
		for (int i = 0; i < n; i++) {                                  \
			const TYPE value = ABS(x[(size_t)i * stride]);          \
			if (__builtin_isnan(value))                            \
				return (value);                                \
			if (__builtin_isinf(value)) {                          \
				scale = value;                                 \
			} else if (scale < value) {                            \
				const TYPE ratio = scale / value;              \
				sumsq = 1 + sumsq * ratio * ratio;              \
				scale = value;                                 \
			} else if (value != 0) {                              \
				const TYPE ratio = value / scale;              \
				sumsq += ratio * ratio;                        \
			}                                                       \
		}                                                               \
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
		return (cb_reduce_asum_##SUFFIX(x, job->n, stride));            \
	}

CB_DOT_NORM(f32, float, __builtin_fabsf, CB_SQRT_F32)
CB_DOT_NORM(f64, double, __builtin_fabs, CB_SQRT_F64)

static inline CB_REDUCE_HD void
cb_reduce_cell(const struct cb_reduce_job *job, void *result)
{
	const size_t stride = (size_t)job->incx;

	if (job->op == CB_REDUCE_AMAX) {
		*(int *)result = job->type == CB_REDUCE_DOUBLE ?
		    cb_reduce_amax_f64((const double *)job->x, job->n, stride) :
		    cb_reduce_amax_f32((const float *)job->x, job->n, stride);
	} else if (job->type == CB_REDUCE_DOUBLE) {
		*(double *)result = cb_reduce_scalar_f64(job);
	} else {
		*(float *)result = cb_reduce_scalar_f32(job);
	}
}

#undef CB_DOT_NORM
#undef CB_SQRT_F32
#undef CB_SQRT_F64
#undef CB_ABS_REDUCTIONS
#undef CB_REDUCE_HD
#endif
