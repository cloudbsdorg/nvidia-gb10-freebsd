/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_TRMV_MATH_H_
#define CUBLAS_TRMV_MATH_H_

#include "trsm_math.h"

#define CB_TRMV_REAL_COEFF(job, a, i, j) ((a)[trsm_index((job), (i), (j))])
#define CB_TRMV_REAL_PRODUCT(a, x) ((a) * (x))
#define CB_TRMV_REAL_ADD(sum, term) ((sum) += (term))
#define CB_TRMV_COMPLEX_ADD(sum, term) do {                                   \
	(sum).x += (term).x;                                                  \
	(sum).y += (term).y;                                                  \
} while (0)

/* Choose the traversal order so other rows consume each original x before its replacement. */
#define CB_TRMV_DEFINE(SUFFIX, TYPE, COEFF, PRODUCT, ADD)                       \
static inline CB_HD void                                                      \
trmv_vector_ ## SUFFIX(const struct cb_trsm_job *job)                          \
{                                                                             \
	const TYPE *a = (const TYPE *)job->a;                                  \
	TYPE *x = (TYPE *)job->b + trsm_rhs_offset(job, 0);                     \
	const int64_t stride = job->vector_stride;                            \
                                                                              \
	for (int remaining = job->order; remaining > 0; remaining--) {         \
		const int step = remaining - 1;                               \
		const int i = trsm_step(job, step);                            \
		TYPE *out = x + i * stride;                                    \
		TYPE sum = *out;                                               \
                                                                              \
		if (!job->unit)                                                \
			sum = PRODUCT(COEFF(job, a, i, i), sum);                \
		for (int next = 0; next < step; next++) {                      \
			const int j = trsm_step(job, next);                    \
			const TYPE term = PRODUCT(COEFF(job, a, i, j),         \
			    x[j * stride]);                                   \
                                                                              \
			ADD(sum, term);                                       \
		}                                                             \
		*out = sum;                                                   \
	}                                                                     \
}

CB_TRMV_DEFINE(f32, float, CB_TRMV_REAL_COEFF, CB_TRMV_REAL_PRODUCT,
    CB_TRMV_REAL_ADD)
CB_TRMV_DEFINE(f64, double, CB_TRMV_REAL_COEFF, CB_TRMV_REAL_PRODUCT,
    CB_TRMV_REAL_ADD)
CB_TRMV_DEFINE(c32, cuComplex, trsm_coefficient_c32, cb_c32_product,
    CB_TRMV_COMPLEX_ADD)
CB_TRMV_DEFINE(c64, cuDoubleComplex, trsm_coefficient_c64, trsm_c64_product,
    CB_TRMV_COMPLEX_ADD)

#undef CB_TRMV_DEFINE
#undef CB_TRMV_COMPLEX_ADD
#undef CB_TRMV_REAL_ADD
#undef CB_TRMV_REAL_PRODUCT
#undef CB_TRMV_REAL_COEFF

static inline CB_HD void
cb_trmv_vector(const struct cb_trsm_job *job)
{
	switch (job->type) {
	case CB_TRSM_F32:
		trmv_vector_f32(job);
		break;
	case CB_TRSM_F64:
		trmv_vector_f64(job);
		break;
	case CB_TRSM_C32:
		trmv_vector_c32(job);
		break;
	case CB_TRSM_C64:
		trmv_vector_c64(job);
		break;
	}
}

#endif /* CUBLAS_TRMV_MATH_H_ */
