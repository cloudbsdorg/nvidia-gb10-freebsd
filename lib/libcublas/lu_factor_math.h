/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_LU_FACTOR_MATH_H_
#define CB_LU_FACTOR_MATH_H_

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

#define CB_LU_REAL_ZERO(value) ((value) == 0)
#define CB_LU_REAL_DIVIDE(x, y) ((x) / (y))
#define CB_LU_REAL_SUB_PRODUCT(value, lhs, rhs) ((value) - (lhs) * (rhs))

/* Each column swaps its pivot into place, then eliminates below it.
 * Whole-row swaps include the earlier multipliers in packed L.
 */
#define CB_LU_FACTOR(SUFFIX, TYPE, ABS, ZERO, DIVIDE, SUB_PRODUCT)               \
	static inline CB_LU_HD int                                            \
	cb_lu_pivot_##SUFFIX(const TYPE *a, int n, int ld, int col)              \
	{                                                                      \
		int pivot = col;                                               \
		for (int row = col + 1; row < n; row++)                         \
			if (ABS(a[cb_lu_index(row, col, ld)]) >                 \
			    ABS(a[cb_lu_index(pivot, col, ld)]))                \
				pivot = row;                                   \
		return (pivot);                                               \
	}                                                                      \
	static inline CB_LU_HD void                                           \
	cb_lu_swap_##SUFFIX(TYPE *a, int ld, int n, int first, int second)       \
	{                                                                      \
		for (int col = 0; col < n; col++) {                            \
			const size_t x = cb_lu_index(first, col, ld);            \
			const size_t y = cb_lu_index(second, col, ld);           \
			const TYPE value = a[x];                               \
			a[x] = a[y];                                            \
			a[y] = value;                                           \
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

CB_LU_FACTOR(f32, float, __builtin_fabsf, CB_LU_REAL_ZERO, CB_LU_REAL_DIVIDE,
    CB_LU_REAL_SUB_PRODUCT)
CB_LU_FACTOR(f64, double, __builtin_fabs, CB_LU_REAL_ZERO, CB_LU_REAL_DIVIDE,
    CB_LU_REAL_SUB_PRODUCT)
CB_LU_FACTOR(c32, cuComplex, cb_lu_complex_magnitude, cb_lu_complex_zero,
    cb_lu_complex_divide, cb_lu_complex_sub_product)

#undef CB_LU_REAL_ZERO
#undef CB_LU_REAL_DIVIDE
#undef CB_LU_REAL_SUB_PRODUCT
#undef CB_LU_FACTOR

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
	}
	return (NULL);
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
	switch (job->type) {
	case CB_LU_FLOAT:
		*info = cb_lu_factor_f32((float *)matrix, job->ld, job->n, pivots);
		break;
	case CB_LU_DOUBLE:
		*info = cb_lu_factor_f64((double *)matrix, job->ld, job->n, pivots);
		break;
	case CB_LU_COMPLEX:
		*info = cb_lu_factor_c32((cuComplex *)matrix, job->ld, job->n, pivots);
		break;
	}
}

#endif
