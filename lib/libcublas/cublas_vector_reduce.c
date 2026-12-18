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

/* Validate the representable address span before either backend indexes it.
 * Widen before taking the magnitude so INT_MIN is representable.
 */
static bool
reduce_span_valid(const void *vector, int n, int stride, size_t width)
{
	const int64_t step = stride;
	const uint64_t magnitude = step < 0 ? -step : step;
	const uint64_t last = (uint64_t)(n - 1) * magnitude;

	return (vector != NULL && step != 0 && last < PTRDIFF_MAX / width &&
	    (uintptr_t)vector <= UINTPTR_MAX - (last + 1) * width);
}

static bool
reduce_inputs_valid(const struct cb_reduce_job *job)
{
	const size_t width = job->type == CB_REDUCE_DOUBLE ?
	    sizeof(double) : sizeof(float);

	return (reduce_span_valid(job->x, job->n, job->incx, width) &&
	    (job->op != CB_REDUCE_DOT ||
	    reduce_span_valid(job->y, job->n, job->incy, width)));
}

static cublasStatus_t
reduce(cublasHandle_t handle, struct cb_reduce_job job, void *result)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (result == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);

	const bool empty = job.n <= 0 ||
	    (job.op != CB_REDUCE_DOT && job.incx <= 0);

	if (!empty && !reduce_inputs_valid(&job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (empty) {
		job.n = 0;
		job.incx = job.incy = 0;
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

static struct cb_reduce_job
reduce_job(enum cb_reduce_op op, enum cb_reduce_type type, int n, const void *x,
    int incx, const void *y, int incy)
{
	return ((struct cb_reduce_job){
	    .op = op, .type = type, .n = n, .x = x, .incx = incx,
	    .y = y, .incy = incy
	});
}

/* Unary reductions share the same signature apart from their scalar types. */
#define CB_REDUCE_UNARY_EXPORT(NAME, INPUT, OUTPUT, OP, TYPE)                   \
	cublasStatus_t                                                         \
	NAME(cublasHandle_t handle, int n, const INPUT *x, int incx, OUTPUT *out) \
	{                                                                      \
		return (reduce(handle, reduce_job(OP, TYPE, n, x, incx, NULL, 0), \
		    out));                                                     \
	}

CB_REDUCE_UNARY_EXPORT(cublasIsamax_v2, float, int, CB_REDUCE_AMAX,
    CB_REDUCE_FLOAT)
CB_REDUCE_UNARY_EXPORT(cublasIdamax_v2, double, int, CB_REDUCE_AMAX,
    CB_REDUCE_DOUBLE)
CB_REDUCE_UNARY_EXPORT(cublasSasum_v2, float, float, CB_REDUCE_ASUM,
    CB_REDUCE_FLOAT)
CB_REDUCE_UNARY_EXPORT(cublasDasum_v2, double, double, CB_REDUCE_ASUM,
    CB_REDUCE_DOUBLE)
CB_REDUCE_UNARY_EXPORT(cublasSnrm2_v2, float, float, CB_REDUCE_NORM,
    CB_REDUCE_FLOAT)
CB_REDUCE_UNARY_EXPORT(cublasDnrm2_v2, double, double, CB_REDUCE_NORM,
    CB_REDUCE_DOUBLE)

#undef CB_REDUCE_UNARY_EXPORT

cublasStatus_t
cublasSdot_v2(cublasHandle_t handle, int n, const float *x, int incx,
    const float *y, int incy, float *result)
{
	return (reduce(handle, reduce_job(CB_REDUCE_DOT, CB_REDUCE_FLOAT, n,
	    x, incx, y, incy), result));
}

cublasStatus_t
cublasDdot_v2(cublasHandle_t handle, int n, const double *x, int incx,
    const double *y, int incy, double *result)
{
	return (reduce(handle, reduce_job(CB_REDUCE_DOT, CB_REDUCE_DOUBLE, n,
	    x, incx, y, incy), result));
}
