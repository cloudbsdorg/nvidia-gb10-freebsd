/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "cublas_vector_update.h"
#include "matrix_memory_region.h"

/* Widen before negating so INT_MIN is representable. */
static int64_t
vector_stride(int increment)
{
	return (increment < 0 ? -(int64_t)increment : increment);
}

/* Public signed increments name a vector from its low address. */
static bool
vector_origin(const void *base, int n, int increment, size_t width,
    int64_t *start)
{
	int64_t stride = vector_stride(increment);
	int64_t end = (n - 1) * stride;
	uintptr_t address = (uintptr_t)base;

	if (base == NULL || increment == 0 ||
	    (uint64_t)end + 1 > PTRDIFF_MAX / width ||
	    (uint64_t)end + 1 > (UINTPTR_MAX - address) / width)
		return (false);
	*start = increment < 0 ? end : 0;
	return (true);
}

static bool
swap_views_compatible(const struct cb_vector_update *job, size_t width)
{
	if (job->swap_x == job->y && (job->incx == job->incy || job->n == 1))
		return (true);

	/* Only active elements matter. Two interleaved views may be disjoint. */
	const struct cb_memory_region x = {
		.first = (uintptr_t)job->swap_x, .width = width,
		.step = (uint64_t)vector_stride(job->incx) * width,
		.count = (uint64_t)job->n
	};
	const struct cb_memory_region y = {
		.first = (uintptr_t)job->y, .width = width,
		.step = (uint64_t)vector_stride(job->incy) * width,
		.count = (uint64_t)job->n
	};

	return (!cb_memory_regions_overlap(&x, &y));
}

static bool
update_vectors_valid(struct cb_vector_update *job, size_t width)
{
	const bool swap = job->op == CB_VECTOR_SWAP;
	const void *x = swap ? job->swap_x : job->x;

	if (!vector_origin(job->y, job->n, job->incy, width, &job->start_y) ||
	    (job->op != CB_VECTOR_SCAL &&
	    !vector_origin(x, job->n, job->incx, width, &job->start_x)))
		return (false);
	return (!swap || swap_views_compatible(job, width));
}

static cublasStatus_t
run_update(cublasHandle_t handle, struct cb_vector_update *job,
    const void *alpha)
{
	size_t width = cb_vector_width(job->type);

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	/* BLAS scaling takes a positive increment; a nonpositive one
	 * has no logical elements to scale. */
	if (job->n <= 0 || (job->op == CB_VECTOR_SCAL && job->incy <= 0))
		return (CUBLAS_STATUS_SUCCESS);
	if (!update_vectors_valid(job, width))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->op == CB_VECTOR_AXPY || job->op == CB_VECTOR_SCAL) {
		if (alpha == NULL)
			return (CUBLAS_STATUS_INVALID_VALUE);
		if (handle->pointer_mode == CUBLAS_POINTER_MODE_DEVICE) {
			job->device_alpha = alpha;
		} else {
			job->host_alpha = cb_vector_value_at(alpha,
			    cb_vector_exec_type(job->type), 0);
			if (job->op == CB_VECTOR_AXPY && job->host_alpha.re == 0.0 &&
			    job->host_alpha.im == 0.0)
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

#define CB_VECTOR_AXPY_EXPORT(NAME, TYPE, DTYPE)                               \
cublasStatus_t                                                                \
NAME(cublasHandle_t handle, int n, const TYPE *alpha, const TYPE *x,           \
    int incx, TYPE *y, int incy)                                              \
{                                                                             \
	struct cb_vector_update job = {                                       \
		.op = CB_VECTOR_AXPY, .type = DTYPE, .n = n,                    \
		.x = x, .incx = incx, .y = y, .incy = incy                      \
	};                                                                    \
	return (run_update(handle, &job, alpha));                              \
}

CB_VECTOR_AXPY_EXPORT(cublasSaxpy_v2, float, CUDA_R_32F)
CB_VECTOR_AXPY_EXPORT(cublasDaxpy_v2, double, CUDA_R_64F)
CB_VECTOR_AXPY_EXPORT(cublasCaxpy_v2, cuComplex, CUDA_C_32F)
CB_VECTOR_AXPY_EXPORT(cublasZaxpy_v2, cuDoubleComplex, CUDA_C_64F)
#undef CB_VECTOR_AXPY_EXPORT

#define CB_VECTOR_COPY_EXPORT(NAME, TYPE, DTYPE)                               \
cublasStatus_t                                                                \
NAME(cublasHandle_t handle, int n, const TYPE *x, int incx, TYPE *y, int incy) \
{                                                                             \
	struct cb_vector_update job = {                                       \
		.op = CB_VECTOR_COPY, .type = DTYPE, .n = n,                    \
		.x = x, .incx = incx, .y = y, .incy = incy                      \
	};                                                                    \
	return (run_update(handle, &job, NULL));                               \
}

CB_VECTOR_COPY_EXPORT(cublasScopy_v2, float, CUDA_R_32F)
CB_VECTOR_COPY_EXPORT(cublasDcopy_v2, double, CUDA_R_64F)
CB_VECTOR_COPY_EXPORT(cublasCcopy_v2, cuComplex, CUDA_C_32F)
CB_VECTOR_COPY_EXPORT(cublasZcopy_v2, cuDoubleComplex, CUDA_C_64F)
#undef CB_VECTOR_COPY_EXPORT

#define CB_VECTOR_SWAP_EXPORT(NAME, TYPE, DTYPE)                             \
cublasStatus_t                                                               \
NAME(cublasHandle_t handle, int n, TYPE *x, int incx, TYPE *y, int incy)     \
{                                                                            \
	struct cb_vector_update job = {                                      \
		.op = CB_VECTOR_SWAP, .type = DTYPE, .n = n,                 \
		.swap_x = x, .incx = incx, .y = y, .incy = incy              \
	};                                                                   \
	return (run_update(handle, &job, NULL));                             \
}

CB_VECTOR_SWAP_EXPORT(cublasSswap_v2, float, CUDA_R_32F)
CB_VECTOR_SWAP_EXPORT(cublasDswap_v2, double, CUDA_R_64F)
CB_VECTOR_SWAP_EXPORT(cublasCswap_v2, cuComplex, CUDA_C_32F)
CB_VECTOR_SWAP_EXPORT(cublasZswap_v2, cuDoubleComplex, CUDA_C_64F)
#undef CB_VECTOR_SWAP_EXPORT

#define CB_VECTOR_SCAL_EXPORT(NAME, TYPE, DTYPE)                               \
cublasStatus_t                                                                \
NAME(cublasHandle_t handle, int n, const TYPE *alpha, TYPE *x, int incx)        \
{                                                                             \
	struct cb_vector_update job = {                                       \
		.op = CB_VECTOR_SCAL, .type = DTYPE, .n = n,                    \
		.y = x, .incy = incx                                          \
	};                                                                    \
	return (run_update(handle, &job, alpha));                              \
}

CB_VECTOR_SCAL_EXPORT(cublasSscal_v2, float, CUDA_R_32F)
CB_VECTOR_SCAL_EXPORT(cublasDscal_v2, double, CUDA_R_64F)
CB_VECTOR_SCAL_EXPORT(cublasCscal_v2, cuComplex, CUDA_C_32F)
CB_VECTOR_SCAL_EXPORT(cublasZscal_v2, cuDoubleComplex, CUDA_C_64F)
#undef CB_VECTOR_SCAL_EXPORT

static cublasStatus_t
update_ex(cublasHandle_t handle, struct cb_vector_update job, const void *alpha,
    cudaDataType_t scalar, cudaDataType_t input, cudaDataType_t execution)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (cb_vector_width(input) == 0 || cb_vector_width(job.type) == 0 ||
	    !cb_vector_exec_valid(scalar) || !cb_vector_exec_valid(execution))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (input != job.type || execution != cb_vector_exec_type(job.type) ||
	    scalar != execution)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	return (run_update(handle, &job, alpha));
}

cublasStatus_t
cb_impl_cublasAxpyEx(const struct cb_args_cublasAxpyEx *a)
{
	struct cb_vector_update job = {
		.op = CB_VECTOR_AXPY, .type = a->yType, .n = a->n,
		.x = a->x, .incx = a->incx, .y = a->y, .incy = a->incy
	};

	return (update_ex(a->handle, job, a->alpha, a->alphaType, a->xType,
	    a->executionType));
}

cublasStatus_t
cublasScalEx(cublasHandle_t handle, int n, const void *alpha,
    cudaDataType_t alphaType, void *x, cudaDataType_t xType,
    int incx, cudaDataType_t executionType)
{
	struct cb_vector_update job = {
		.op = CB_VECTOR_SCAL, .type = xType, .n = n,
		.y = x, .incy = incx
	};

	return (update_ex(handle, job, alpha, alphaType, xType, executionType));
}
