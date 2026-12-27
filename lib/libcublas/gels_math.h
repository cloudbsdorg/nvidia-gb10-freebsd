/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GELS_MATH_H_
#define CUBLAS_GELS_MATH_H_

#include "cublas_qr.h"
#include "trsm_math.h"

struct cb_gels_job {
	const void *a_array;
	const void *c_array;
	int *device_info;
	int m, n, nrhs, lda, ldc, batch;
	cudaDataType_t type;
	enum cb_trsm_type solve_type;
};

static inline CB_HD bool
gels_has_work(const struct cb_gels_job *job)
{
	return (job->n != 0 && job->nrhs != 0);
}

static inline CB_HD void
gels_factor(const struct cb_gels_job *job, void *a, void *c)
{
	for (int k = 0; k < job->n; k++) {
		const struct cb_vector_value tau = cb_qr_factor_column(job->type,
		    a, job->m, job->n, job->lda, k);
		const void *packed = cb_qr_cell(a, job->type, job->lda, k, k);

		for (int rhs = 0; rhs < job->nrhs; rhs++)
			cb_qr_apply_reflector(job->type, packed, job->m - k, tau,
			    cb_qr_cell(c, job->type, job->ldc, k, rhs));
	}
}

static inline CB_HD int
gels_rank_info(const struct cb_gels_job *job, void *a)
{
	for (int k = 0; k < job->n; k++) {
		const void *cell = cb_qr_cell(a, job->type, job->lda, k, k);
		const struct cb_vector_value diagonal = cb_vector_value_at(cell,
		    job->type, 0);

		if (diagonal.re == 0 && diagonal.im == 0)
			return (k + 1);
	}
	return (0);
}

static inline CB_HD void
gels_backsolve(const struct cb_gels_job *job, const void *a, void *c)
{
	struct cb_trsm_job solve;
	struct cb_trsm_factor solve_factor;
	struct cb_trsm_members solve_members;

	__builtin_memset(&solve, 0, sizeof(solve));
	solve.a = a;
	solve.b = c;
	if (job->solve_type == CB_TRSM_C32)
		solve.alpha.complex_f32.x = 1.0f;
	else if (job->solve_type == CB_TRSM_C64)
		solve.alpha.complex_f64.x = 1.0;
	else
		solve.alpha.real = 1;
	solve.order = job->n;
	solve.lda = job->lda;
	solve.rhs_stride = job->ldc;
	solve.vector_stride = 1;
	solve.type = job->solve_type;
	solve_members.a_ptr = solve.a;
	solve_members.b_ptr = solve.b;
	solve_members.a_array = solve.batch.a_array;
	solve_members.b_array = solve.batch.b_array;
	trsm_alpha_host(&solve, NULL, &solve_factor);
	for (int rhs = 0; rhs < job->nrhs; rhs++)
		cb_trsm_rhs(&solve, rhs, solve_factor, solve_members);
}

static inline CB_HD void
cb_gels_solve(const struct cb_gels_job *job, int member)
{
	int info = 0;

	if (gels_has_work(job)) {
		void *a = cb_qr_batch_entry(job->a_array, job->type, member);
		void *c = cb_qr_batch_entry(job->c_array, job->type, member);

		if (a == NULL || c == NULL)
			return;
		gels_factor(job, a, c);
		info = gels_rank_info(job, a);
		if (info == 0)
			gels_backsolve(job, a, c);
	}
	if (job->device_info != NULL)
		job->device_info[member] = info;
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_gels(const struct cb_gels_job *job, cudaStream_t stream);
#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_GELS_MATH_H_ */
