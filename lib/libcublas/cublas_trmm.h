/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_CUBLAS_TRMM_H_
#define CB_CUBLAS_TRMM_H_

#include "matrix_add_math.h"

struct cb_trmm_job {
	const void *a, *b;
	void *c;
	struct cb_matrix_add_scalar alpha;
	int m, n, lda, ldb, ldc;
	cudaDataType_t type;
	cublasSideMode_t side;
	cublasFillMode_t uplo;
	cublasOperation_t trans;
	cublasDiagType_t diag;
};

static inline CB_HD int
cb_trmm_order(const struct cb_trmm_job *job)
{
	return (job->side == CUBLAS_SIDE_LEFT ? job->m : job->n);
}

static inline CB_HD bool
cb_trmm_forward(const struct cb_trmm_job *job)
{
	const bool stored_upper = job->uplo == CUBLAS_FILL_MODE_UPPER;
	const bool effective_upper = stored_upper == (job->trans == CUBLAS_OP_N);

	return (effective_upper == (job->side == CUBLAS_SIDE_LEFT));
}

static inline CB_HD struct cb_vector_value
cb_trmm_coefficient(const struct cb_trmm_job *job, int row, int col)
{
	if (row == col && job->diag == CUBLAS_DIAG_UNIT) {
		const struct cb_vector_value one = {1, 0};

		return (one);
	}

	struct cb_vector_value value = cb_vector_value_at(job->a, job->type,
	    cb_op_index(row, col, job->lda, job->trans));

	if (job->trans == CUBLAS_OP_C)
		value.im = -value.im;
	return (value);
}

static inline CB_HD struct cb_vector_value
cb_trmm_dot(const struct cb_trmm_job *job, int row, int col)
{
	const bool left = job->side == CUBLAS_SIDE_LEFT;
	const bool forward = cb_trmm_forward(job);
	const int at = left ? row : col;
	const int begin = forward ? at : 0;
	const int end = forward ? cb_trmm_order(job) : at + 1;
	struct cb_vector_value sum = {0, 0};

	for (int k = begin; k < end; k++) {
		const int ai = left ? row : k;
		const int aj = left ? k : col;
		const int bi = left ? k : row;
		const int bj = left ? col : k;
		const struct cb_vector_value a = cb_trmm_coefficient(job, ai, aj);
		const struct cb_vector_value b = cb_vector_value_at(job->b,
		    job->type, (int64_t)bj * job->ldb + bi);

		sum = left ? cb_vector_madd(a, b, sum, job->type) :
		    cb_vector_madd(b, a, sum, job->type);
	}
	return (sum);
}

static inline CB_HD void
cb_trmm_cell(const struct cb_trmm_job *job, struct cb_vector_value alpha,
    int row, int col)
{
	struct cb_vector_value result = {0, 0};

	if (!cb_matrix_add_scalar_zero(alpha))
		result = cb_vector_product(alpha, cb_trmm_dot(job, row, col),
		    job->type);
	cb_vector_store_at(job->c, job->type, (int64_t)col * job->ldc + row, result);
}

static inline CB_HD int
cb_trmm_independent_count(const struct cb_trmm_job *job)
{
	return (job->side == CUBLAS_SIDE_LEFT ? job->n : job->m);
}

/* Each column (left multiply) or row (right multiply) is independent.
 * In traversal order, the current dot uses its own input and entries that
 * the traversal has yet to overwrite, so exact B/C aliasing needs no scratch. */
static inline CB_HD void
cb_trmm_line(const struct cb_trmm_job *job, struct cb_vector_value alpha,
    int line)
{
	const bool left = job->side == CUBLAS_SIDE_LEFT;
	const bool forward = cb_trmm_forward(job);
	const int order = cb_trmm_order(job);

	for (int step = 0; step < order; step++) {
		const int at = forward ? step : order - 1 - step;

		cb_trmm_cell(job, alpha, left ? at : line, left ? line : at);
	}
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_trmm(const struct cb_trmm_job *, cudaStream_t);
#ifdef __cplusplus
}
#endif

#endif /* CB_CUBLAS_TRMM_H_ */
