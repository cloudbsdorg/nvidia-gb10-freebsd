/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_getri.h"
#include "cublas_internal.h"
#include "cublas_solver_span.h"

static bool
getri_geometry(const struct cb_getri_job *job)
{
	const int n = job->shape.order;
	const int min_ld = n > 0 ? n : 1;
	const size_t width = cb_vector_width(job->shape.storage);

	return (n >= 0 && job->batch >= 0 && job->shape.lda >= min_ld &&
	    job->shape.ldc >= min_ld &&
	    cb_solver_extent_fits(n, n, job->shape.lda, width) &&
	    cb_solver_extent_fits(n, n, job->shape.ldc, width));
}

static bool
getri_buffers(const struct cb_getri_job *job, bool host)
{
	const int n = job->shape.order;

	if (job->info == NULL)
		return (false);
	if (n == 0)
		return (true);
	if (job->factors == NULL || job->output == NULL)
		return (false);
	if (job->pivots != NULL && !cb_solver_extent_fits(n, job->batch, n,
	    sizeof(*job->pivots)))
		return (false);
	if (host) {
		for (int member = 0; member < job->batch; member++)
			if (!cb_getri_members_valid(&job->shape,
			    cb_inverse_batch_address(job->factors, member),
			    cb_inverse_batch_address(job->output, member)))
				return (false);
	}
	return (true);
}

static cublasStatus_t
getri(cublasHandle_t handle, const struct cb_getri_job *job)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!getri_geometry(job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->batch == 0)
		return (CUBLAS_STATUS_SUCCESS);

	const bool host = handle->backend == &cb_backend_host;

	if (!getri_buffers(job, host))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (host) {
		for (size_t member = 0; member < (size_t)job->batch; member++)
			cb_getri_member(job, member);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_getri_device(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

#define CB_GETRI(PREFIX, STORAGE, SOLVE_TYPE)                                   \
cublasStatus_t                                                                  \
cb_impl_cublas ## PREFIX ## getriBatched(                                       \
    const struct cb_args_cublas ## PREFIX ## getriBatched *args)                \
{                                                                               \
	const struct cb_getri_job job = {                                        \
		.factors = args->Aarray, .output = args->Carray,                  \
		.pivots = args->PivotArray, .info = args->infoArray,              \
		.batch = args->batchSize,                                       \
		.shape = {                                                      \
			.order = args->n, .lda = args->lda, .ldc = args->ldc,     \
			.storage = STORAGE, .solve_type = SOLVE_TYPE            \
		}                                                               \
	};                                                                      \
	return (getri(args->handle, &job));                                      \
}

CB_GETRI(S, CUDA_R_32F, CB_TRSM_F32)
CB_GETRI(D, CUDA_R_64F, CB_TRSM_F64)
CB_GETRI(C, CUDA_C_32F, CB_TRSM_C32)
CB_GETRI(Z, CUDA_C_64F, CB_TRSM_C64)

#undef CB_GETRI
