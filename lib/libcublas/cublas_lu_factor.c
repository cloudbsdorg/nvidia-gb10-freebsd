/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>

#include "cublas_backend.h"
#include "cublas_internal.h"
#include "lu_factor_math.h"

#ifdef CB_HAVE_DEVICE
cublasStatus_t cb_lu_factor_device(const struct cb_lu_job *, cudaStream_t);
#endif

static enum cb_lu_info
lu_geometry(const struct cb_lu_job *job)
{
	if (job->n < 0)
		return (CB_LU_INFO_INVALID_N);
	if (job->ld < 1 || job->ld < job->n)
		return (CB_LU_INFO_INVALID_LD);
	if (job->batch < 0)
		return (CB_LU_INFO_INVALID_BATCH);
	if ((size_t)job->n > PTRDIFF_MAX / cb_lu_type_size(job->type) /
	    (size_t)job->ld)
		return (CB_LU_INFO_INVALID_LD);
	return (CB_LU_INFO_SUCCESS);
}

static enum cb_lu_info
lu_buffers(const struct cb_lu_job *job)
{
	if (job->batch == 0)
		return (CB_LU_INFO_SUCCESS);
	if (job->info == NULL)
		return (CB_LU_INFO_INVALID_OUTPUT);
	if (job->n == 0)
		return (CB_LU_INFO_SUCCESS);
	if (job->matrices == NULL)
		return (CB_LU_INFO_INVALID_ARRAY);
	if (job->pivots != NULL &&
	    (size_t)job->n > PTRDIFF_MAX / sizeof(*job->pivots) / (size_t)job->batch)
		return (CB_LU_INFO_INVALID_PIVOTS);
	return (CB_LU_INFO_SUCCESS);
}

static cublasStatus_t
lu_dispatch(cublasHandle_t h, const struct cb_lu_job *job)
{
	if (h->backend == &cb_backend_host) {
		for (size_t member = 0; member < (size_t)job->batch; member++)
			cb_lu_member(job, member);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	if (h->backend == &cb_backend_device)
		return (cb_lu_factor_device(job, h->stream));
#endif
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

static bool
lu_host_matrices_valid(const struct cb_lu_job *job)
{
	if (job->n == 0)
		return (true);
	for (size_t member = 0; member < (size_t)job->batch; member++)
		if (cb_lu_matrix(job, member) == NULL)
			return (false);
	return (true);
}

static cublasStatus_t
lu_factor(cublasHandle_t handle, struct cb_lu_job job)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	job.diagnostic = lu_geometry(&job);
	if (job.diagnostic == CB_LU_INFO_SUCCESS)
		job.diagnostic = lu_buffers(&job);
	if (job.diagnostic == CB_LU_INFO_SUCCESS &&
	    handle->backend == &cb_backend_host && !lu_host_matrices_valid(&job))
		job.diagnostic = CB_LU_INFO_INVALID_ARRAY;
	if (job.diagnostic != CB_LU_INFO_SUCCESS) {
		if (job.info != NULL && job.batch > 0)
			(void)lu_dispatch(handle, &job);
		return (CUBLAS_STATUS_INVALID_VALUE);
	}
	return (job.batch == 0 ? CUBLAS_STATUS_SUCCESS : lu_dispatch(handle, &job));
}

cublasStatus_t
cublasSgetrfBatched(cublasHandle_t handle, int n, float *const Aarray[],
    int lda, int *PivotArray, int *infoArray, int batchSize)
{
	const struct cb_lu_job job = {
		.matrices = Aarray, .pivots = PivotArray, .info = infoArray,
		.n = n, .ld = lda, .batch = batchSize, .type = CB_LU_FLOAT
	};

	return (lu_factor(handle, job));
}

cublasStatus_t
cublasDgetrfBatched(cublasHandle_t handle, int n, double *const Aarray[],
    int lda, int *PivotArray, int *infoArray, int batchSize)
{
	const struct cb_lu_job job = {
		.matrices = Aarray, .pivots = PivotArray, .info = infoArray,
		.n = n, .ld = lda, .batch = batchSize, .type = CB_LU_DOUBLE
	};

	return (lu_factor(handle, job));
}

cublasStatus_t
cublasCgetrfBatched(cublasHandle_t handle, int n, cuComplex *const Aarray[],
    int lda, int *PivotArray, int *infoArray, int batchSize)
{
	const struct cb_lu_job job = {
		.matrices = Aarray, .pivots = PivotArray, .info = infoArray,
		.n = n, .ld = lda, .batch = batchSize, .type = CB_LU_COMPLEX
	};

	return (lu_factor(handle, job));
}

cublasStatus_t
cublasZgetrfBatched(cublasHandle_t handle, int n, cuDoubleComplex *const Aarray[],
    int lda, int *PivotArray, int *infoArray, int batchSize)
{
	const struct cb_lu_job job = {
		.matrices = Aarray, .pivots = PivotArray, .info = infoArray,
		.n = n, .ld = lda, .batch = batchSize, .type = CB_LU_COMPLEX_DOUBLE
	};

	return (lu_factor(handle, job));
}
