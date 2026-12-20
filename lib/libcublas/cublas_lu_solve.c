/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "lu_solve_math.h"

enum lu_solve_argument {
	LU_SOLVE_OK = 0,
	LU_SOLVE_OP = -2,
	LU_SOLVE_ORDER = -3,
	LU_SOLVE_RHS = -4,
	LU_SOLVE_A = -5,
	LU_SOLVE_LDA = -6,
	LU_SOLVE_PIVOTS = -7,
	LU_SOLVE_B = -8,
	LU_SOLVE_LDB = -9,
	LU_SOLVE_BATCH = -11
};

static bool
extent_fits(int rows, int cols, int ld, size_t width)
{
	const int64_t last = (int64_t)(cols - 1) * ld + rows - 1;

	return (last < PTRDIFF_MAX / (int64_t)width);
}

static enum lu_solve_argument
lu_solve_shape(const struct cb_lu_solve *job)
{
	const int n = job->order;
	const int min_ld = n > 0 ? n : 1;

	if (job->operation != CUBLAS_OP_N && job->operation != CUBLAS_OP_T &&
	    job->operation != CUBLAS_OP_C)
		return (LU_SOLVE_OP);
	if (n < 0)
		return (LU_SOLVE_ORDER);
	if (job->nrhs < 0)
		return (LU_SOLVE_RHS);
	if (job->lda < min_ld || !extent_fits(n, n, job->lda, job->width))
		return (LU_SOLVE_LDA);
	if (job->ldb < min_ld || !extent_fits(n, job->nrhs, job->ldb, job->width))
		return (LU_SOLVE_LDB);
	if (job->batch < 0)
		return (LU_SOLVE_BATCH);
	return (LU_SOLVE_OK);
}

static enum lu_solve_argument
lu_solve_arrays(const struct cb_lu_solve *job, bool host)
{
	if (job->a == NULL)
		return (LU_SOLVE_A);
	if (job->b == NULL)
		return (LU_SOLVE_B);
	if (job->pivots != NULL && !extent_fits(job->order, job->batch,
	    job->order, sizeof(*job->pivots)))
		return (LU_SOLVE_PIVOTS);
	if (host) {
		for (int i = 0; i < job->batch; i++) {
			if (job->a[i] == NULL)
				return (LU_SOLVE_A);
			if (job->b[i] == NULL)
				return (LU_SOLVE_B);
		}
	}
	return (LU_SOLVE_OK);
}

static cublasStatus_t
lu_solve(cublasHandle_t handle, struct cb_lu_solve *job, int *info)
{
	bool host;

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (info == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*info = lu_solve_shape(job);
	if (*info != LU_SOLVE_OK)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->order == 0 || job->nrhs == 0 || job->batch == 0)
		return (CUBLAS_STATUS_SUCCESS);

	host = handle->backend == &cb_backend_host;
	*info = lu_solve_arrays(job, host);
	if (*info != LU_SOLVE_OK)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (host) {
		for (int member = 0; member < job->batch; member++)
			for (int rhs = 0; rhs < job->nrhs; rhs++)
				cb_lu_solve_rhs(job, member, rhs);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	job->stream = handle->stream;
	return (cb_device_lu_solve(job));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

#define CB_GETRS(PREFIX, TYPE, KIND)                                         \
cublasStatus_t                                                               \
cb_impl_cublas ## PREFIX ## getrsBatched(                                    \
    const struct cb_args_cublas ## PREFIX ## getrsBatched *args)             \
{                                                                            \
	struct cb_lu_solve job = {                                           \
		.a = (const void *const *)args->Aarray,                      \
		.b = (void *const *)args->Barray,                            \
		.pivots = args->devIpiv,                                     \
		.order = args->n, .nrhs = args->nrhs,                        \
		.lda = args->lda, .ldb = args->ldb, .batch = args->batchSize,\
		.type = KIND, .operation = args->trans, .width = sizeof(TYPE)\
	};                                                                   \
                                                                             \
	return (lu_solve(args->handle, &job, args->info));                   \
}

CB_GETRS(S, float, CB_TRSM_F32)
CB_GETRS(D, double, CB_TRSM_F64)
CB_GETRS(C, cuComplex, CB_TRSM_C32)
CB_GETRS(Z, cuDoubleComplex, CB_TRSM_C64)
#undef CB_GETRS
