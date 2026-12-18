/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>

#include "cublas_backend.h"
#include "cublas_internal.h"
#include "vector_reduce_math.h"

#ifdef CB_HAVE_DEVICE
cublasStatus_t cb_reduce_device(const struct cb_reduce_job *, void *,
    cudaStream_t, cublasPointerMode_t);
#endif

/* Validate the representable address span before either backend indexes it. */
static bool
reduce_span_valid(const struct cb_reduce_job *job)
{
	const size_t width = job->type == CB_REDUCE_DOUBLE ?
	    sizeof(double) : sizeof(float);
	const uint64_t last = (uint64_t)(job->n - 1) * (uint64_t)job->incx;

	return (job->x != NULL && last < PTRDIFF_MAX / width &&
	    (uintptr_t)job->x <= UINTPTR_MAX - (last + 1) * width);
}

static cublasStatus_t
reduce(cublasHandle_t handle, struct cb_reduce_job job, void *result)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (result == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);

	const bool empty = job.n <= 0 || job.incx <= 0;

	if (!empty && !reduce_span_valid(&job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (empty) {
		job.n = 0;
		job.incx = 0;
	}
	if (handle->pointer_mode == CUBLAS_POINTER_MODE_HOST &&
	    (empty || handle->backend == &cb_backend_host)) {
		cb_reduce_cell(&job, result);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	if (handle->backend == &cb_backend_device)
		return (cb_reduce_device(&job, result, handle->stream,
		    handle->pointer_mode));
#endif
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cublasIsamax_v2(cublasHandle_t handle, int n, const float *x, int incx,
    int *result)
{
	const struct cb_reduce_job job = {
		.x = x, .n = n, .incx = incx,
		.op = CB_REDUCE_AMAX, .type = CB_REDUCE_FLOAT
	};

	return (reduce(handle, job, result));
}

cublasStatus_t
cublasIdamax_v2(cublasHandle_t handle, int n, const double *x, int incx,
    int *result)
{
	const struct cb_reduce_job job = {
		.x = x, .n = n, .incx = incx,
		.op = CB_REDUCE_AMAX, .type = CB_REDUCE_DOUBLE
	};

	return (reduce(handle, job, result));
}

cublasStatus_t
cublasSasum_v2(cublasHandle_t handle, int n, const float *x, int incx,
    float *result)
{
	const struct cb_reduce_job job = {
		.x = x, .n = n, .incx = incx,
		.op = CB_REDUCE_ASUM, .type = CB_REDUCE_FLOAT
	};

	return (reduce(handle, job, result));
}

cublasStatus_t
cublasDasum_v2(cublasHandle_t handle, int n, const double *x, int incx,
    double *result)
{
	const struct cb_reduce_job job = {
		.x = x, .n = n, .incx = incx,
		.op = CB_REDUCE_ASUM, .type = CB_REDUCE_DOUBLE
	};

	return (reduce(handle, job, result));
}
