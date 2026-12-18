/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>

#include "cublas_backend.h"
#include "cublas_internal.h"
#include "cublas_vector_update.h"

/* Public signed increments name a vector from its low address. Widen
 * before negating so that INT_MIN is also representable. */
static bool
vector_origin(const void *base, int n, int increment, size_t width,
    int64_t *start)
{
	int64_t stride = increment < 0 ? -(int64_t)increment : increment;
	int64_t end = (n - 1) * stride;
	uintptr_t address = (uintptr_t)base;

	if (base == NULL || increment == 0 ||
	    (uint64_t)end + 1 > PTRDIFF_MAX / width ||
	    (uint64_t)end + 1 > (UINTPTR_MAX - address) / width)
		return (false);
	*start = increment < 0 ? end : 0;
	return (true);
}

static cublasStatus_t
run_update(cublasHandle_t handle, struct cb_vector_update *job,
    const void *alpha)
{
	size_t width = job->type == CUDA_R_64F ? sizeof(double) : sizeof(float);

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	/* BLAS scaling takes a positive increment; a nonpositive one
	 * has no logical elements to scale. */
	if (job->n <= 0 || (job->op == CB_VECTOR_SCAL && job->incy <= 0))
		return (CUBLAS_STATUS_SUCCESS);
	if (!vector_origin(job->y, job->n, job->incy, width, &job->start_y) ||
	    (job->op != CB_VECTOR_SCAL &&
	    !vector_origin(job->x, job->n, job->incx, width, &job->start_x)))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->op != CB_VECTOR_COPY) {
		if (alpha == NULL)
			return (CUBLAS_STATUS_INVALID_VALUE);
		if (handle->pointer_mode == CUBLAS_POINTER_MODE_DEVICE) {
			job->device_alpha = alpha;
		} else {
			job->host_alpha = job->type == CUDA_R_64F ?
			    *(const double *)alpha : *(const float *)alpha;
			if (job->op == CB_VECTOR_AXPY && job->host_alpha == 0.0)
				return (CUBLAS_STATUS_SUCCESS);
		}
	}

	if (handle->backend == &cb_backend_host) {
		if (job->device_alpha != NULL)
			return (CUBLAS_STATUS_NOT_SUPPORTED);
		for (int i = 0; i < job->n; i++)
			cb_vector_update_cell(job, i);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_device_vector_update(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

cublasStatus_t
cublasSaxpy_v2(cublasHandle_t handle, int n, const float *alpha,
    const float *x, int incx, float *y, int incy)
{
	struct cb_vector_update job = {
		.op = CB_VECTOR_AXPY, .type = CUDA_R_32F, .n = n,
		.x = x, .incx = incx, .y = y, .incy = incy
	};

	return (run_update(handle, &job, alpha));
}

cublasStatus_t
cublasDaxpy_v2(cublasHandle_t handle, int n, const double *alpha,
    const double *x, int incx, double *y, int incy)
{
	struct cb_vector_update job = {
		.op = CB_VECTOR_AXPY, .type = CUDA_R_64F, .n = n,
		.x = x, .incx = incx, .y = y, .incy = incy
	};

	return (run_update(handle, &job, alpha));
}

cublasStatus_t
cublasScopy_v2(cublasHandle_t handle, int n, const float *x, int incx,
    float *y, int incy)
{
	struct cb_vector_update job = {
		.op = CB_VECTOR_COPY, .type = CUDA_R_32F, .n = n,
		.x = x, .incx = incx, .y = y, .incy = incy
	};

	return (run_update(handle, &job, NULL));
}

cublasStatus_t
cublasDcopy_v2(cublasHandle_t handle, int n, const double *x, int incx,
    double *y, int incy)
{
	struct cb_vector_update job = {
		.op = CB_VECTOR_COPY, .type = CUDA_R_64F, .n = n,
		.x = x, .incx = incx, .y = y, .incy = incy
	};

	return (run_update(handle, &job, NULL));
}

cublasStatus_t
cublasSscal_v2(cublasHandle_t handle, int n, const float *alpha, float *x, int incx)
{
	struct cb_vector_update job = {
		.op = CB_VECTOR_SCAL, .type = CUDA_R_32F, .n = n,
		.y = x, .incy = incx
	};

	return (run_update(handle, &job, alpha));
}

cublasStatus_t
cublasDscal_v2(cublasHandle_t handle, int n, const double *alpha, double *x,
    int incx)
{
	struct cb_vector_update job = {
		.op = CB_VECTOR_SCAL, .type = CUDA_R_64F, .n = n,
		.y = x, .incy = incx
	};

	return (run_update(handle, &job, alpha));
}
