/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_RANKK_H_
#define CB_RANKK_H_

#include "vector_value.h"

struct cb_rankk_job {
	const void *a, *device_alpha, *device_beta;
	void *c;
	struct cb_vector_value alpha, beta;
	int n, k, lda, ldc;
	cudaDataType_t type;
	cublasFillMode_t uplo;
	cublasOperation_t trans;
};

static inline CB_HD bool
cb_rankk_scalar_zero(struct cb_vector_value value)
{
	return (value.re == 0 && value.im == 0);
}

static inline CB_HD bool
cb_rankk_stores(cublasFillMode_t uplo, int row, int col)
{
	return (uplo == CUBLAS_FILL_MODE_UPPER ? row <= col : row >= col);
}

static inline CB_HD struct cb_vector_value
cb_syrk_dot(const struct cb_rankk_job *job, int row, int col)
{
	struct cb_vector_value sum = {0, 0};

	for (int p = 0; p < job->k; p++) {
		const struct cb_vector_value x = cb_vector_value_at(job->a,
		    job->type, cb_op_index(row, p, job->lda, job->trans));
		const struct cb_vector_value y = cb_vector_value_at(job->a,
		    job->type, cb_op_index(col, p, job->lda, job->trans));

		sum = cb_vector_madd(x, y, sum, job->type);
	}
	return (sum);
}

static inline CB_HD void
cb_rankk_cell(const struct cb_rankk_job *job, struct cb_vector_value alpha,
    struct cb_vector_value beta, int row, int col)
{
	const int64_t at = (int64_t)col * job->ldc + row;
	struct cb_vector_value result = {0, 0};

	if (job->k != 0 && !cb_rankk_scalar_zero(alpha))
		result = cb_vector_product(alpha, cb_syrk_dot(job, row, col),
		    job->type);
	if (!cb_rankk_scalar_zero(beta)) {
		const struct cb_vector_value old =
		    cb_vector_value_at(job->c, job->type, at);
		result = cb_vector_madd(beta, old, result, job->type);
	}
	cb_vector_store_at(job->c, job->type, at, result);
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_rankk(const struct cb_rankk_job *, cudaStream_t);
#ifdef __cplusplus
}
#endif

#endif /* CB_RANKK_H_ */
