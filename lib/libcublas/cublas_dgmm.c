/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_dgmm.h"
#include "cublas_internal.h"
#include "matrix_memory_region.h"

static bool
dgmm_shape_valid(const struct cb_dgmm_job *job)
{
	const int minimum_ld = job->m > 0 ? job->m : 1;

	return ((job->side == CUBLAS_SIDE_LEFT || job->side == CUBLAS_SIDE_RIGHT) &&
	    job->m >= 0 && job->n >= 0 && job->lda >= minimum_ld &&
	    job->ldc >= minimum_ld);
}

static bool
dgmm_output_alias_valid(const struct cb_memory_region *a,
    const struct cb_memory_region *x, const struct cb_memory_region *c)
{
	if (a->first == c->first ? a->step != c->step : cb_memory_regions_overlap(a, c))
		return (false);
	return (!cb_memory_regions_overlap(x, c));
}

static bool
dgmm_buffers_valid(struct cb_dgmm_job *job)
{
	const size_t width = cb_vector_width(job->type);
	const uint64_t column = (uint64_t)job->m * width;
	const int count = job->side == CUBLAS_SIDE_LEFT ? job->m : job->n;
	const int64_t stride = job->incx < 0 ? -(int64_t)job->incx : job->incx;
	const struct cb_memory_region a = {
		(uintptr_t)job->a, column, (uint64_t)job->lda * width, (uint64_t)job->n
	};
	const struct cb_memory_region c = {
		(uintptr_t)job->c, column, (uint64_t)job->ldc * width, (uint64_t)job->n
	};
	const struct cb_memory_region x = {
		(uintptr_t)job->x, width, stride == 0 ? width : stride * width,
		stride == 0 ? 1 : (uint64_t)count
	};

	if (!cb_memory_region_fits(&a) || !cb_memory_region_fits(&c) || !cb_memory_region_fits(&x))
		return (false);
	if (!dgmm_output_alias_valid(&a, &x, &c))
		return (false);
	job->diagonal_start = job->incx < 0 ? (count - 1) * stride : 0;
	return (true);
}

static cublasStatus_t
dgmm(cublasHandle_t handle, struct cb_dgmm_job *job)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!dgmm_shape_valid(job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->m == 0 || job->n == 0)
		return (CUBLAS_STATUS_SUCCESS);
	if (!dgmm_buffers_valid(job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (handle->backend == &cb_backend_host) {
		for (int col = 0; col < job->n; col++)
			for (int row = 0; row < job->m; row++)
				cb_dgmm_cell(job, row, col);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_device_dgmm(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

#define CB_DGMM(PREFIX, TYPE)                                                \
cublasStatus_t                                                               \
cb_impl_cublas ## PREFIX ## dgmm(                                            \
    const struct cb_args_cublas ## PREFIX ## dgmm *args)                     \
{                                                                            \
	struct cb_dgmm_job job = {                                           \
		.a = args->A, .x = args->x, .c = args->C, .m = args->m,        \
		.n = args->n, .lda = args->lda, .ldc = args->ldc,              \
		.incx = args->incx, .type = TYPE, .side = args->mode            \
	};                                                                   \
                                                                             \
	return (dgmm(args->handle, &job));                                   \
}

CB_DGMM(S, CUDA_R_32F)
CB_DGMM(D, CUDA_R_64F)
CB_DGMM(C, CUDA_C_32F)
CB_DGMM(Z, CUDA_C_64F)
#undef CB_DGMM
