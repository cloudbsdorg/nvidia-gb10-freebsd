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
	bool hermitian;
	bool packed_complex_input;
};

static inline CB_HD cudaDataType_t
cb_rankk_scale_type(const struct cb_rankk_job *job)
{
	if (!job->hermitian)
		return (job->type);
	return (cb_vector_wide(job->type) ? CUDA_R_64F : CUDA_R_32F);
}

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
cb_rankk_operand(const struct cb_rankk_job *job, int row, int p)
{
	const int64_t at = cb_op_index(row, p, job->lda, job->trans);

	if (job->packed_complex_input) {
		const cuComplex x = cb_load_c32(job->a, CB_C8I, at);
		const struct cb_vector_value value = {x.x, x.y};

		return (value);
	}
	return (cb_vector_value_at(job->a, job->type, at));
}

static inline CB_HD struct cb_vector_value
cb_rankk_dot(const struct cb_rankk_job *job, int row, int col)
{
	struct cb_vector_value sum = {0, 0};

	for (int p = 0; p < job->k; p++) {
		struct cb_vector_value x = cb_rankk_operand(job, row, p);
		struct cb_vector_value y = cb_rankk_operand(job, col, p);

		if (job->hermitian) {
			if (job->trans == CUBLAS_OP_C)
				x.im = -x.im;
			else
				y.im = -y.im;
		}
		sum = cb_vector_madd(x, y, sum, job->type);
	}
	return (sum);
}

static inline CB_HD void
cb_syrk_cell(const struct cb_rankk_job *job, struct cb_vector_value alpha,
    struct cb_vector_value beta, int row, int col)
{
	const int64_t at = (int64_t)col * job->ldc + row;
	struct cb_vector_value result = {0, 0};

	if (job->k != 0 && !cb_rankk_scalar_zero(alpha))
		result = cb_vector_product(alpha, cb_rankk_dot(job, row, col),
		    job->type);
	if (!cb_rankk_scalar_zero(beta)) {
		const struct cb_vector_value old =
		    cb_vector_value_at(job->c, job->type, at);
		result = cb_vector_madd(beta, old, result, job->type);
	}
	cb_vector_store_at(job->c, job->type, at, result);
}

static inline CB_HD double
cb_rankk_real_madd(double a, double b, double c, bool wide)
{
	return (wide ? __builtin_fma(a, b, c) :
	    __builtin_fmaf((float)a, (float)b, (float)c));
}

static inline CB_HD double
cb_herk_diagonal(const struct cb_rankk_job *job, int i, bool wide)
{
	double sum = 0;

	for (int p = 0; p < job->k; p++) {
		const struct cb_vector_value x = cb_vector_value_at(job->a,
		    job->type, cb_op_index(i, p, job->lda, job->trans));

		sum = cb_rankk_real_madd(x.re, x.re, sum, wide);
		sum = cb_rankk_real_madd(x.im, x.im, sum, wide);
	}
	return (sum);
}

static inline CB_HD struct cb_vector_value
cb_herk_product(const struct cb_rankk_job *job, double alpha, int row, int col,
    bool wide)
{
	if (alpha == 0 || job->k == 0)
		return ((struct cb_vector_value){0, 0});
	if (row == col)
		return ((struct cb_vector_value){
		    cb_rankk_real_madd(alpha, cb_herk_diagonal(job, row, wide), 0, wide), 0
		});
	const struct cb_vector_value product = cb_rankk_dot(job, row, col);

	return ((struct cb_vector_value){
	    cb_rankk_real_madd(alpha, product.re, 0, wide),
	    cb_rankk_real_madd(alpha, product.im, 0, wide)
	});
}

static inline CB_HD void
cb_herk_cell(const struct cb_rankk_job *job, double alpha, double beta,
    int row, int col)
{
	const int64_t at = (int64_t)col * job->ldc + row;
	const bool wide = cb_vector_wide(job->type);
	struct cb_vector_value result = cb_herk_product(job, alpha, row, col, wide);

	if (beta != 0) {
		const struct cb_vector_value old = cb_vector_value_at(job->c,
		    job->type, at);

		result.re = cb_rankk_real_madd(beta, old.re, result.re, wide);
		if (row != col)
			result.im = cb_rankk_real_madd(beta, old.im, result.im, wide);
	}
	cb_vector_store_at(job->c, job->type, at, result);
}

static inline CB_HD void
cb_rankk_cell(const struct cb_rankk_job *job, struct cb_vector_value alpha,
    struct cb_vector_value beta, int row, int col)
{
	if (job->hermitian)
		cb_herk_cell(job, alpha.re, beta.re, row, col);
	else
		cb_syrk_cell(job, alpha, beta, row, col);
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_rankk(const struct cb_rankk_job *, cudaStream_t);
#ifdef __cplusplus
}
#endif

#endif /* CB_RANKK_H_ */
