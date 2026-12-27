/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_LU_SOLVE_MATH_H_
#define CUBLAS_LU_SOLVE_MATH_H_

#include <stddef.h>

#include "trsm_math.h"

#ifdef __CUDACC__
#define CB_LU_SOLVE_HD __host__ __device__
#else
#define CB_LU_SOLVE_HD
#endif

/* TRSM's column solve consumes the packed L and U in place. */
struct cb_lu_solve {
	const void *const *a;
	void *const *b;
	const int *pivots;
	cudaStream_t stream;
	int order, nrhs, lda, ldb, batch;
	enum cb_trsm_type type;
	cublasOperation_t operation;
	size_t width;
};

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_device_lu_solve(const struct cb_lu_solve *job);
#ifdef __cplusplus
}
#endif

enum { CB_FIRST_PIVOT_ROW = 1 };

static inline CB_LU_SOLVE_HD void
lu_swap(unsigned char *a, unsigned char *b, size_t width)
{
	for (size_t i = 0; i < width; i++) {
		const unsigned char value = a[i];

		a[i] = b[i];
		b[i] = value;
	}
}

/* Pivot indices are one-based. Apply them in reverse for a transposed solve. */
static inline CB_LU_SOLVE_HD void
lu_permute(const struct cb_lu_solve *job, const int *pivots, unsigned char *rhs)
{
	for (int i = 0; i < job->order; i++) {
		const int row = job->operation == CUBLAS_OP_N ?
		    i : job->order - 1 - i;
		const int pivot = pivots[row];

		if (pivot >= CB_FIRST_PIVOT_ROW && pivot <= job->order &&
		    pivot != row + CB_FIRST_PIVOT_ROW)
			lu_swap(rhs + row * job->width,
			    rhs + (pivot - CB_FIRST_PIVOT_ROW) * job->width,
			    job->width);
	}
}

static inline CB_LU_SOLVE_HD void
cb_lu_solve_column(const struct cb_lu_solve *job, const void *factor,
    const int *pivots, unsigned char *column)
{
	const bool transposed = job->operation != CUBLAS_OP_N;
	const cuComplex one = {1.0f, 0.0f};
	const cuDoubleComplex one_c64 = {1.0, 0.0};
#ifdef __cplusplus
	struct cb_trsm_job solve = {};
#else
	struct cb_trsm_job solve = {0};
#endif
	struct cb_trsm_factor solve_factor;
	struct cb_trsm_members solve_members;

	solve.a = factor;
	solve.b = column;
	solve.alpha.real = 1.0;
	solve.lda = job->lda;
	solve.order = job->order;
	solve.vector_stride = 1;
	solve.type = job->type;
	solve.a_transposed = transposed;
	solve.conjugate = job->operation == CUBLAS_OP_C;
	solve.forward = true;
	solve.unit = !transposed;

	if (job->type == CB_TRSM_C32)
		solve.alpha.complex_f32 = one;
	else if (job->type == CB_TRSM_C64)
		solve.alpha.complex_f64 = one_c64;
	if (!transposed && pivots != NULL)
		lu_permute(job, pivots, column);
	solve_members.a_ptr = solve.a;
	solve_members.b_ptr = solve.b;
	solve_members.a_array = solve.batch.a_array;
	solve_members.b_array = solve.batch.b_array;
	trsm_alpha_host(&solve, NULL, &solve_factor);
	cb_trsm_rhs(&solve, 0, solve_factor, solve_members);
	solve.forward = false;
	solve.unit = transposed;
	cb_trsm_rhs(&solve, 0, solve_factor, solve_members);
	if (transposed && pivots != NULL)
		lu_permute(job, pivots, column);
}

static inline CB_LU_SOLVE_HD void
cb_lu_solve_rhs(const struct cb_lu_solve *job, int member, int rhs)
{
	unsigned char *column = (unsigned char *)job->b[member] +
	    (int64_t)rhs * job->ldb * job->width;
	const int *pivots = job->pivots == NULL ? NULL :
	    job->pivots + (int64_t)member * job->order;

	cb_lu_solve_column(job, job->a[member], pivots, column);
}

#undef CB_LU_SOLVE_HD
#endif /* CUBLAS_LU_SOLVE_MATH_H_ */
