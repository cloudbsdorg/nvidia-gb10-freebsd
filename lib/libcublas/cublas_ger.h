/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GER_H_
#define CUBLAS_GER_H_

#include "vector_value.h"

struct cb_ger_job {
	const void *x, *y, *device_alpha;
	void *a;
	struct cb_vector_value alpha;
	int m, n, lda, incx, incy;
	int64_t x_start, y_start;
	cudaDataType_t type;
	bool conjugate_y;
};

static inline CB_HD bool
cb_ger_alpha_zero(struct cb_vector_value alpha)
{
	return (alpha.re == 0.0 && alpha.im == 0.0);
}

static inline CB_HD void
cb_ger_cell(const struct cb_ger_job *job, struct cb_vector_value alpha,
    int row, int col)
{
	const int64_t at = (int64_t)col * job->lda + row;
	const int64_t xi = job->x_start + (int64_t)row * job->incx;
	const int64_t yi = job->y_start + (int64_t)col * job->incy;
	const struct cb_vector_value x = cb_vector_value_at(job->x, job->type, xi);
	struct cb_vector_value y = cb_vector_value_at(job->y, job->type, yi);
	const struct cb_vector_value a = cb_vector_value_at(job->a, job->type, at);

	if (job->conjugate_y)
		y.im = -y.im;
	const struct cb_vector_value factor = cb_vector_product(alpha, y, job->type);

	cb_vector_store_at(job->a, job->type, at,
	    cb_vector_madd(x, factor, a, job->type));
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_ger(const struct cb_ger_job *job, cudaStream_t stream);
#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_GER_H_ */
