/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_LU_FACTOR_MATH_H_
#define CB_LU_FACTOR_MATH_H_

#include <float.h>

#include "lu_scalar_math.h"

enum cb_lu_info {
	CB_LU_INFO_SUCCESS = 0,
	CB_LU_INFO_INVALID_N = -2,
	CB_LU_INFO_INVALID_ARRAY = -3,
	CB_LU_INFO_INVALID_LD = -4,
	CB_LU_INFO_INVALID_PIVOTS = -5,
	CB_LU_INFO_INVALID_OUTPUT = -6,
	CB_LU_INFO_INVALID_BATCH = -7
};

struct cb_lu_job {
	const void *matrices;
	int *pivots, *info;
	int n, ld, batch;
	enum cb_lu_info diagnostic;
	enum cb_lu_type type;
};

static inline CB_LU_HD double
cb_lu_complex_magnitude(cuComplex value)
{
	/* LU row pivots use the complex BLAS absolute-value ordering. */
	return (__builtin_fabs((double)value.x) + __builtin_fabs((double)value.y));
}

/* Scale both 1-norms by the same factor if either sum could overflow.
 * The unscaled path preserves the ordering of tiny and subnormal pivots. */
static inline CB_LU_HD bool
cb_lu_complex_f64_pivot_greater(cuDoubleComplex candidate, cuDoubleComplex pivot)
{
	const double cr = __builtin_fabs(candidate.x);
	const double ci = __builtin_fabs(candidate.y);
	const double pr = __builtin_fabs(pivot.x);
	const double pi = __builtin_fabs(pivot.y);
	const double half_max = DBL_MAX / 2;

	if (cr > half_max || ci > half_max || pr > half_max || pi > half_max)
		return (cr / 2 + ci / 2 > pr / 2 + pi / 2);
	return (cr + ci > pr + pi);
}

#define CB_LU_F32_PIVOT_GREATER(x, y) (__builtin_fabsf(x) > __builtin_fabsf(y))
#define CB_LU_F64_PIVOT_GREATER(x, y) (__builtin_fabs(x) > __builtin_fabs(y))
#define CB_LU_COMPLEX_PIVOT_GREATER(x, y) \
    (cb_lu_complex_magnitude(x) > cb_lu_complex_magnitude(y))

#define CB_LU_REAL_ZERO(value) ((value) == 0)
#define CB_LU_REAL_DIVIDE(x, y) ((x) / (y))
#define CB_LU_REAL_SUB_PRODUCT(value, lhs, rhs) ((value) - (lhs) * (rhs))

#if defined(__CUDA_ARCH__) && defined(CB_SCALAR_PTX)
template<typename T>
static inline __device__ void
cb_swap_value(T &x, T &y)
{
	const T tmp = x;
	x = y;
	y = tmp;
}

/* Keep the two components in registers across the shared-memory stores. */
static inline __device__ void
cb_swap_value(cuDoubleComplex &x, cuDoubleComplex &y)
{
	cb_swap_value(x.x, y.x);
	cb_swap_value(x.y, y.y);
}
#define CB_SWAP(TYPE, x, y) cb_swap_value(x, y)
#else
#define CB_SWAP(TYPE, x, y) do { const TYPE tmp = (x); (x) = (y); (y) = tmp; } while (0)
#endif

/* Each column swaps its pivot into place, then eliminates below it.
 * Whole-row swaps include the earlier multipliers in packed L.
 */
#define CB_LU_FACTOR(SUFFIX, TYPE, GREATER, ZERO, DIVIDE, SUB_PRODUCT)               \
	static inline CB_LU_HD int                                            \
	cb_lu_pivot_##SUFFIX(const TYPE *a, int n, int ld, int col)              \
	{                                                                      \
		int pivot = col;                                               \
		for (int row = col + 1; row < n; row++)                         \
			if (GREATER(a[cb_lu_index(row, col, ld)],               \
			    a[cb_lu_index(pivot, col, ld)]))                    \
				pivot = row;                                   \
		return (pivot);                                               \
	}                                                                      \
	static inline CB_LU_HD void                                           \
	cb_lu_swap_##SUFFIX(TYPE *a, int ld, int n, int first, int second)       \
	{                                                                      \
		for (int col = 0; col < n; col++) {                            \
			const size_t x = cb_lu_index(first, col, ld);            \
			const size_t y = cb_lu_index(second, col, ld);           \
			CB_SWAP(TYPE, a[x], a[y]);                              \
		}                                                               \
	}                                                                      \
	static inline CB_LU_HD void                                           \
	cb_lu_eliminate_##SUFFIX(TYPE *a, int ld, int n, int col, TYPE diagonal) \
	{                                                                      \
		for (int row = col + 1; row < n; row++) {                       \
			const size_t at = cb_lu_index(row, col, ld);           \
			const TYPE factor = DIVIDE(a[at], diagonal);           \
			a[at] = factor;                                        \
			for (int j = col + 1; j < n; j++) {                     \
				const size_t cell = cb_lu_index(row, j, ld);    \
				const TYPE upper = a[cb_lu_index(col, j, ld)];  \
				a[cell] = SUB_PRODUCT(a[cell], factor, upper); \
			}                                                       \
		}                                                               \
	}                                                                      \
	static inline CB_LU_HD int                                            \
	cb_lu_factor_##SUFFIX(TYPE *a, int ld, int n, int *pivots)                \
	{                                                                      \
		if (pivots != NULL)                                            \
			for (int col = 0; col < n; col++)                       \
				pivots[col] = col + 1;                         \
		for (int col = 0; col < n; col++) {                             \
			int pivot = col;                                       \
			if (pivots != NULL) {                                  \
				pivot = cb_lu_pivot_##SUFFIX(a, n, ld, col);    \
				pivots[col] = pivot + 1;                       \
			}                                                       \
			const TYPE diagonal = a[cb_lu_index(pivot, col, ld)];   \
			if (ZERO(diagonal))                                    \
				return (col + 1);                              \
			if (pivot != col)                                      \
				cb_lu_swap_##SUFFIX(a, ld, n, col, pivot);     \
			cb_lu_eliminate_##SUFFIX(a, ld, n, col, diagonal);      \
		}                                                               \
		return (CB_LU_INFO_SUCCESS);                                   \
	}

CB_LU_FACTOR(f32, float, CB_LU_F32_PIVOT_GREATER, CB_LU_REAL_ZERO,
    CB_LU_REAL_DIVIDE, CB_LU_REAL_SUB_PRODUCT)
CB_LU_FACTOR(f64, double, CB_LU_F64_PIVOT_GREATER, CB_LU_REAL_ZERO,
    CB_LU_REAL_DIVIDE, CB_LU_REAL_SUB_PRODUCT)
CB_LU_FACTOR(c32, cuComplex, CB_LU_COMPLEX_PIVOT_GREATER, cb_lu_complex_zero,
    cb_lu_complex_divide, cb_lu_complex_sub_product)
CB_LU_FACTOR(c64, cuDoubleComplex, cb_lu_complex_f64_pivot_greater,
    cb_lu_complex_f64_zero, cb_c64_divide, cb_lu_complex_f64_sub_product)

#undef CB_LU_F32_PIVOT_GREATER
#undef CB_LU_F64_PIVOT_GREATER
#undef CB_LU_COMPLEX_PIVOT_GREATER
#undef CB_LU_REAL_ZERO
#undef CB_LU_REAL_DIVIDE
#undef CB_LU_REAL_SUB_PRODUCT
#undef CB_LU_FACTOR
#undef CB_SWAP

static inline CB_LU_HD void *
cb_lu_matrix(const struct cb_lu_job *job, size_t member)
{
	switch (job->type) {
	case CB_LU_FLOAT:
		return (((float *const *)job->matrices)[member]);
	case CB_LU_DOUBLE:
		return (((double *const *)job->matrices)[member]);
	case CB_LU_COMPLEX:
		return (((cuComplex *const *)job->matrices)[member]);
	case CB_LU_COMPLEX_DOUBLE:
		return (((cuDoubleComplex *const *)job->matrices)[member]);
	}
	return (NULL);
}

static inline CB_LU_HD int
cb_lu_factor_matrix(enum cb_lu_type type, void *matrix, int ld, int n,
    int *pivots)
{
	switch (type) {
	case CB_LU_FLOAT:
		return (cb_lu_factor_f32((float *)matrix, ld, n, pivots));
	case CB_LU_DOUBLE:
		return (cb_lu_factor_f64((double *)matrix, ld, n, pivots));
	case CB_LU_COMPLEX:
		return (cb_lu_factor_c32((cuComplex *)matrix, ld, n, pivots));
	case CB_LU_COMPLEX_DOUBLE:
		return (cb_lu_factor_c64((cuDoubleComplex *)matrix, ld, n, pivots));
	}
	return (CB_LU_INFO_INVALID_ARRAY);
}

static inline CB_LU_HD void
cb_lu_member(const struct cb_lu_job *job, size_t member)
{
	int *info = &job->info[member];

	if (job->diagnostic != CB_LU_INFO_SUCCESS || job->n == 0) {
		*info = job->diagnostic;
		return;
	}
	void *matrix = cb_lu_matrix(job, member);
	int *pivots = job->pivots == NULL ? NULL : job->pivots + member * job->n;

	if (matrix == NULL) {
		*info = CB_LU_INFO_INVALID_ARRAY;
		return;
	}
	*info = cb_lu_factor_matrix(job->type, matrix, job->ld, job->n, pivots);
}

#endif
