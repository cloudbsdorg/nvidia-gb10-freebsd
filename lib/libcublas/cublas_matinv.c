/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdlib.h>

#include "cublas_backend.h"
#include "cublas_internal.h"
#include "cublas_matinv.h"
#include "cublas_solver_span.h"

static bool
matinv_geometry(const struct cb_matinv_job *job)
{
	const int n = job->shape.order;
	const int min_ld = n > 0 ? n : 1;
	const size_t width = cb_vector_width(job->shape.storage);

	return (n >= 0 && n <= CB_MATINV_MAX_ORDER && job->batch >= 0 &&
	    job->input_ld >= min_ld && job->shape.ldc >= min_ld &&
	    cb_solver_extent_fits(n, n, job->input_ld, width) &&
	    cb_solver_extent_fits(n, n, job->shape.ldc, width));
}

static bool
matinv_buffers(const struct cb_matinv_job *job, bool host)
{
	if (job->info == NULL)
		return (false);
	if (job->shape.order == 0)
		return (true);
	if (job->input == NULL || job->output == NULL)
		return (false);
	if (host) {
		for (int member = 0; member < job->batch; member++)
			if (cb_inverse_batch_address(job->input, member) == NULL ||
			    cb_inverse_batch_address(job->output, member) == NULL)
				return (false);
	}
	return (true);
}

static cublasStatus_t
matinv_host(const struct cb_matinv_job *job)
{
	int pivots[CB_MATINV_MAX_ORDER];
	const size_t order = (size_t)job->shape.order;
	void *factor = NULL;

	if (order != 0) {
		const size_t bytes = order * order * cb_vector_width(job->shape.storage);

		factor = malloc(bytes);
		if (factor == NULL)
			return (CUBLAS_STATUS_ALLOC_FAILED);
	}
	for (size_t member = 0; member < (size_t)job->batch; member++)
		cb_matinv_member(job, member, factor, pivots);
	free(factor);
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
matinv(cublasHandle_t handle, const struct cb_matinv_job *job)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!matinv_geometry(job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->batch == 0)
		return (CUBLAS_STATUS_SUCCESS);

	const bool host = handle->backend == &cb_backend_host;

	if (!matinv_buffers(job, host))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (host)
		return (matinv_host(job));
#ifdef CB_HAVE_DEVICE
	return (cb_matinv_device(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

#define CB_MATINV(PREFIX, TYPE, STORAGE, FACTOR_TYPE, SOLVE_TYPE)               \
cublasStatus_t                                                                  \
cublas ## PREFIX ## matinvBatched(cublasHandle_t handle, int n,                  \
    const TYPE *const input[], int lda, TYPE *const output[], int ldc,          \
    int *info, int batch)                                                      \
{                                                                               \
	const struct cb_matinv_job job = {                                       \
		.input = input, .output = output, .info = info, .batch = batch,  \
		.input_ld = lda, .factor_type = FACTOR_TYPE,                     \
		.shape = {                                                      \
			.order = n, .lda = n, .ldc = ldc,                        \
			.storage = STORAGE, .solve_type = SOLVE_TYPE            \
		}                                                               \
	};                                                                      \
	return (matinv(handle, &job));                                           \
}

CB_MATINV(S, float, CUDA_R_32F, CB_LU_FLOAT, CB_TRSM_F32)
CB_MATINV(D, double, CUDA_R_64F, CB_LU_DOUBLE, CB_TRSM_F64)
CB_MATINV(C, cuComplex, CUDA_C_32F, CB_LU_COMPLEX, CB_TRSM_C32)
CB_MATINV(Z, cuDoubleComplex, CUDA_C_64F, CB_LU_COMPLEX_DOUBLE, CB_TRSM_C64)

#undef CB_MATINV
