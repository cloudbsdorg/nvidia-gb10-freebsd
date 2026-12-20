/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_DGMM_H_
#define CUBLAS_DGMM_H_

#include <cublas_v2.h>

#include "vector_value.h"

struct cb_dgmm_job {
	const void *a, *x;
	void *c;
	int m, n, lda, ldc, incx;
	int64_t diagonal_start;
	cudaDataType_t type;
	cublasSideMode_t side;
};

static inline CB_HD void
cb_dgmm_cell(const struct cb_dgmm_job *job, int row, int col)
{
	const int diagonal = job->side == CUBLAS_SIDE_LEFT ? row : col;
	const int64_t x_index = job->diagonal_start + (int64_t)diagonal * job->incx;
	const int64_t a_index = (int64_t)col * job->lda + row;
	const int64_t c_index = (int64_t)col * job->ldc + row;
	const struct cb_vector_value a = cb_vector_value_at(job->a, job->type, a_index);
	const struct cb_vector_value x = cb_vector_value_at(job->x, job->type, x_index);

	cb_vector_store_at(job->c, job->type, c_index, cb_vector_product(a, x, job->type));
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_dgmm(const struct cb_dgmm_job *job, cudaStream_t stream);
#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_DGMM_H_ */
