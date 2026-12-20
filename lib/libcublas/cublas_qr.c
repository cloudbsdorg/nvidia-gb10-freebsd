/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "cublas_qr.h"

enum cb_qr_info {
	CB_QR_VALID = 0,
	CB_QR_INVALID_ROWS = -2,
	CB_QR_INVALID_COLUMNS = -3,
	CB_QR_INVALID_A = -4,
	CB_QR_INVALID_LDA = -5,
	CB_QR_INVALID_TAU = -6,
	CB_QR_INVALID_BATCH = -8
};

static enum cb_qr_info
qr_shape(const struct cb_qr_job *job)
{
	const int minimum_ld = job->m > 0 ? job->m : 1;

	if (job->m < 0)
		return (CB_QR_INVALID_ROWS);
	if (job->n < 0)
		return (CB_QR_INVALID_COLUMNS);
	if (job->lda < minimum_ld)
		return (CB_QR_INVALID_LDA);
	if (job->batch < 0)
		return (CB_QR_INVALID_BATCH);
	if (job->n > 0 && job->m > 0) {
		const uint64_t elements = (uint64_t)(job->n - 1) * job->lda +
		    job->m;

		if (elements > PTRDIFF_MAX / cb_vector_width(job->type))
			return (CB_QR_INVALID_LDA);
	}
	return (CB_QR_VALID);
}

static enum cb_qr_info
qr_arrays(const struct cb_qr_job *job, bool host)
{
	if (job->matrices == NULL)
		return (CB_QR_INVALID_A);
	if (job->taus == NULL)
		return (CB_QR_INVALID_TAU);
	if (host) {
		for (int member = 0; member < job->batch; member++) {
			if (cb_qr_batch_entry(job->matrices, job->type, member) == NULL)
				return (CB_QR_INVALID_A);
			if (cb_qr_batch_entry(job->taus, job->type, member) == NULL)
				return (CB_QR_INVALID_TAU);
		}
	}
	return (CB_QR_VALID);
}

static cublasStatus_t
qr_batched(cublasHandle_t handle, const struct cb_qr_job *job, int *info)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (info == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*info = qr_shape(job);
	if (*info != CB_QR_VALID)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->m == 0 || job->n == 0 || job->batch == 0)
		return (CUBLAS_STATUS_SUCCESS);

	const bool host = handle->backend == &cb_backend_host;

	*info = qr_arrays(job, host);
	if (*info != CB_QR_VALID)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (host) {
		for (size_t member = 0; member < (size_t)job->batch; member++)
			cb_qr_factor_member(job, member);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_qr_device(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

#define CB_QR_EXPORT(PREFIX, TYPE, DTYPE)                                      \
cublasStatus_t                                                                 \
cublas ## PREFIX ## geqrfBatched(cublasHandle_t handle, int m, int n,            \
    TYPE *const matrices[], int lda, TYPE *const taus[], int *info, int batch)  \
{                                                                              \
	const struct cb_qr_job job = {                                          \
		.matrices = matrices, .taus = taus, .m = m, .n = n, .lda = lda,   \
		.batch = batch, .type = DTYPE                                   \
	};                                                                    \
	return (qr_batched(handle, &job, info));                                \
}

CB_QR_EXPORT(S, float, CUDA_R_32F)
CB_QR_EXPORT(D, double, CUDA_R_64F)
CB_QR_EXPORT(C, cuComplex, CUDA_C_32F)
CB_QR_EXPORT(Z, cuDoubleComplex, CUDA_C_64F)

#undef CB_QR_EXPORT
