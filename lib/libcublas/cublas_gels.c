/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "cublas_solver_span.h"
#include "gels_math.h"

/* The host diagnostic stores the negated position of an invalid argument. */
enum gels_argument {
	GELS_OK,
	GELS_ROWS = 3,
	GELS_COLS,
	GELS_RHS,
	GELS_A,
	GELS_LDA,
	GELS_C,
	GELS_LDC,
	GELS_BATCH = 12
};

static int
gels_shape(const struct cb_gels_job *job)
{
	const int min_ld = job->m > 0 ? job->m : 1;
	const size_t width = cb_vector_width(job->type);

	if (job->m < 0)
		return (-GELS_ROWS);
	if (job->n < 0)
		return (-GELS_COLS);
	if (job->nrhs < 0)
		return (-GELS_RHS);
	if (job->lda < min_ld || !cb_solver_extent_fits(job->m, job->n,
	    job->lda, width))
		return (-GELS_LDA);
	if (job->ldc < min_ld || !cb_solver_extent_fits(job->m, job->nrhs,
	    job->ldc, width))
		return (-GELS_LDC);
	if (job->batch < 0)
		return (-GELS_BATCH);
	return (GELS_OK);
}

static int
gels_arrays(const struct cb_gels_job *job, bool host)
{
	const enum cb_qr_table_state table = cb_qr_check_tables(job->a_array,
	    job->c_array, job->type, job->batch, host);

	if (table == CB_QR_FIRST_TABLE_INVALID)
		return (-GELS_A);
	return (table == CB_QR_SECOND_TABLE_INVALID ? -GELS_C : GELS_OK);
}

static cublasStatus_t
gels_dispatch(cublasHandle_t handle, const struct cb_gels_job *job, int *info)
{
	const bool host = handle->backend == &cb_backend_host;

	if (gels_has_work(job)) {
		*info = gels_arrays(job, host);
		if (*info != GELS_OK)
			return (CUBLAS_STATUS_INVALID_VALUE);
	}
	if (host) {
		for (int member = 0; member < job->batch; member++)
			cb_gels_solve(job, member);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_device_gels(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

static cublasStatus_t
gels(cublasHandle_t handle, cublasOperation_t op, int *info,
    const struct cb_gels_job *job)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (info == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*info = gels_shape(job);
	if (*info != GELS_OK)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (op != CUBLAS_OP_N || job->m < job->n)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	if (job->batch == 0 || (!gels_has_work(job) && job->device_info == NULL))
		return (CUBLAS_STATUS_SUCCESS);

	return (gels_dispatch(handle, job, info));
}

#define CB_GELS(PREFIX, CUDA_TYPE, SOLVE_TYPE)                               \
cublasStatus_t                                                               \
cb_impl_cublas ## PREFIX ## gelsBatched(                                     \
    const struct cb_args_cublas ## PREFIX ## gelsBatched *args)              \
{                                                                            \
	const struct cb_gels_job job = {                                     \
		.a_array = args->Aarray, .c_array = args->Carray,             \
		.device_info = args->devInfoArray, .m = args->m,              \
		.n = args->n, .nrhs = args->nrhs, .lda = args->lda,            \
		.ldc = args->ldc, .batch = args->batchSize,                    \
		.type = CUDA_TYPE, .solve_type = SOLVE_TYPE                    \
	};                                                                   \
                                                                             \
	return (gels(args->handle, args->trans, args->info, &job));           \
}

CB_GELS(S, CUDA_R_32F, CB_TRSM_F32)
CB_GELS(D, CUDA_R_64F, CB_TRSM_F64)
CB_GELS(C, CUDA_C_32F, CB_TRSM_C32)
CB_GELS(Z, CUDA_C_64F, CB_TRSM_C64)
#undef CB_GELS
