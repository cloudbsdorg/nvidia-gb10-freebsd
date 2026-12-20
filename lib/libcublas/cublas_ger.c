/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_ger.h"
#include "cublas_internal.h"
#include "matrix_memory_region.h"

static bool
ger_shape_valid(const struct cb_ger_job *job)
{
	const int minimum_ld = job->m > 0 ? job->m : 1;

	return (job->m >= 0 && job->n >= 0 && job->lda >= minimum_ld &&
	    job->incx != 0 && job->incy != 0);
}

static struct cb_memory_region
ger_vector_region(const void *base, int count, int inc, size_t width)
{
	const int64_t stride = inc;

	return ((struct cb_memory_region){
	    .first = (uintptr_t)base, .width = width, .count = count,
	    .step = (stride < 0 ? -stride : stride) * width
	});
}

static bool
ger_buffers_valid(struct cb_ger_job *job, const struct cb_memory_region *alpha)
{
	const size_t width = cb_vector_width(job->type);
	const struct cb_memory_region x = ger_vector_region(job->x, job->m,
	    job->incx, width);
	const struct cb_memory_region y = ger_vector_region(job->y, job->n,
	    job->incy, width);
	const struct cb_memory_region a = {
	    .first = (uintptr_t)job->a, .width = (uint64_t)job->m * width,
	    .step = (uint64_t)job->lda * width, .count = job->n
	};

	if (!cb_memory_region_fits(&a) || !cb_memory_region_fits(&x) ||
	    !cb_memory_region_fits(&y))
		return (false);
	/* Each output is independent only when it cannot change an operand. */
	if (cb_memory_regions_overlap(&a, &x) ||
	    cb_memory_regions_overlap(&a, &y) ||
	    (alpha != NULL && cb_memory_regions_overlap(&a, alpha)))
		return (false);
	job->x_start = job->incx < 0 ? (int64_t)((x.count - 1) * (x.step / width)) : 0;
	job->y_start = job->incy < 0 ? (int64_t)((y.count - 1) * (y.step / width)) : 0;
	return (true);
}

static cublasStatus_t
ger_dispatch(cublasHandle_t handle, const struct cb_ger_job *job)
{
	if (handle->backend == &cb_backend_host) {
		if (job->device_alpha != NULL)
			return (CUBLAS_STATUS_NOT_SUPPORTED);
		for (int col = 0; col < job->n; col++)
			for (int row = 0; row < job->m; row++)
				cb_ger_cell(job, job->alpha, row, col);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_device_ger(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

static cublasStatus_t
ger(cublasHandle_t handle, const void *alpha, struct cb_ger_job *job)
{
	const size_t width = cb_vector_width(job->type);
	const struct cb_memory_region scalar = {
	    .first = (uintptr_t)alpha, .width = width, .step = width, .count = 1
	};

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!ger_shape_valid(job) || !cb_memory_region_fits(&scalar))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->m == 0 || job->n == 0)
		return (CUBLAS_STATUS_SUCCESS);

	const bool device_scalar = handle->pointer_mode == CUBLAS_POINTER_MODE_DEVICE;

	if (!ger_buffers_valid(job, device_scalar ? &scalar : NULL))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (device_scalar)
		job->device_alpha = alpha;
	else {
		job->alpha = cb_vector_value_at(alpha, job->type, 0);
		if (cb_ger_alpha_zero(job->alpha))
			return (CUBLAS_STATUS_SUCCESS);
	}
	return (ger_dispatch(handle, job));
}

#define CB_GER(NAME, TYPE, CONJUGATE)                                   \
cublasStatus_t                                                          \
cb_impl_ ## NAME(const struct cb_args_ ## NAME *args)                   \
{                                                                       \
	struct cb_ger_job job = {                                       \
		.a = args->A, .x = args->x, .y = args->y,                \
		.m = args->m, .n = args->n, .lda = args->lda,            \
		.incx = args->incx, .incy = args->incy, .type = TYPE,    \
		.conjugate_y = CONJUGATE                                \
	};                                                              \
                                                                        \
	return (ger(args->handle, args->alpha, &job));                   \
}

CB_GER(cublasSger_v2, CUDA_R_32F, false)
CB_GER(cublasDger_v2, CUDA_R_64F, false)
CB_GER(cublasCgeru_v2, CUDA_C_32F, false)
CB_GER(cublasZgeru_v2, CUDA_C_64F, false)
CB_GER(cublasCgerc_v2, CUDA_C_32F, true)
CB_GER(cublasZgerc_v2, CUDA_C_64F, true)
#undef CB_GER
