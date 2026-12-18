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

enum cb_reduce_op { CB_REDUCE_AMAX, CB_REDUCE_ASUM };
enum cb_reduce_type { CB_REDUCE_FLOAT, CB_REDUCE_DOUBLE };

struct cb_reduce_job {
	const void *x;
	int n, incx;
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

static inline CB_REDUCE_HD void
cb_reduce_cell(const struct cb_reduce_job *job, void *result)
{
	const size_t stride = (size_t)job->incx;

	if (job->op == CB_REDUCE_AMAX) {
		*(int *)result = job->type == CB_REDUCE_DOUBLE ?
		    cb_reduce_amax_f64((const double *)job->x, job->n, stride) :
		    cb_reduce_amax_f32((const float *)job->x, job->n, stride);
	} else if (job->type == CB_REDUCE_DOUBLE) {
		*(double *)result = cb_reduce_asum_f64((const double *)job->x,
		    job->n, stride);
	} else {
		*(float *)result = cb_reduce_asum_f32((const float *)job->x,
		    job->n, stride);
	}
}

#undef CB_ABS_REDUCTIONS
#undef CB_REDUCE_HD
#endif
