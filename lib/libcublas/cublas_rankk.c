/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "cublas_rankk.h"
#include "matrix_memory_region.h"
#ifdef CB_HAVE_DEVICE
#include "matrix_add_runtime.h"
#endif

static bool
rankk_transpose_valid(const struct cb_rankk_job *job)
{
	if (job->trans == CUBLAS_OP_N)
		return (true);
	if (job->hermitian)
		return (job->trans == CUBLAS_OP_C);
	return (job->trans == CUBLAS_OP_T ||
	    (job->trans == CUBLAS_OP_C && !cb_vector_complex(job->type)));
}

static bool
rankk_shape_valid(const struct cb_rankk_job *job)
{
	const int a_rows = job->trans == CUBLAS_OP_N ? job->n : job->k;

	return ((job->uplo == CUBLAS_FILL_MODE_UPPER ||
	    job->uplo == CUBLAS_FILL_MODE_LOWER) &&
	    rankk_transpose_valid(job) && job->n >= 0 && job->k >= 0 &&
	    job->lda >= 1 && job->lda >= a_rows && job->ldc >= 1 &&
	    job->ldc >= job->n);
}

static struct cb_memory_region
rankk_region(const void *base, int rows, int cols, int ld, size_t width)
{
	return ((struct cb_memory_region){
	    .first = (uintptr_t)base, .width = (uint64_t)rows * width,
	    .step = (uint64_t)ld * width, .count = (uint64_t)cols
	});
}

static bool
rankk_input_readable(const struct cb_rankk_job *job, const struct cb_memory_region *c)
{
	if (job->k == 0)
		return (true);

	const bool no_transpose = job->trans == CUBLAS_OP_N;
	const int rows = no_transpose ? job->n : job->k;
	const int cols = no_transpose ? job->k : job->n;
	const size_t width = job->packed_complex_input ?
	    cb_dtype_size(CB_C8I) : cb_vector_width(job->type);
	const struct cb_memory_region a = rankk_region(job->a, rows, cols,
	    job->lda, width);

	return (cb_memory_region_fits(&a) && !cb_memory_regions_overlap(&a, c));
}

#ifdef CB_HAVE_DEVICE
static cublasStatus_t
rankk_device_scales(cublasHandle_t handle, struct cb_rankk_job *job,
    const struct cb_memory_region *alpha, const struct cb_memory_region *beta,
    const struct cb_memory_region *c, bool readable)
{
	if (cb_memory_regions_overlap(c, alpha) || cb_memory_regions_overlap(c, beta))
		return (CUBLAS_STATUS_INVALID_VALUE);
	job->device_beta = (const void *)beta->first;
	if (readable) {
		job->device_alpha = (const void *)alpha->first;
		return (CUBLAS_STATUS_SUCCESS);
	}

	/* Only an unreadable input needs its device scale before submission. */
	cublasStatus_t status = cb_matrix_read_device_scalar((const void *)alpha->first,
	    cb_rankk_scale_type(job), handle->stream, &job->alpha);

	if (status == CUBLAS_STATUS_SUCCESS && !cb_rankk_scalar_zero(job->alpha))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (status);
}
#endif

static cublasStatus_t
rankk_dispatch(cublasHandle_t handle, const struct cb_rankk_job *job)
{
	if (handle->backend == &cb_backend_host) {
		for (int col = 0; col < job->n; col++) {
			const bool upper = job->uplo == CUBLAS_FILL_MODE_UPPER;
			const int first = upper ? 0 : col;
			const int end = upper ? col + 1 : job->n;

			for (int row = first; row < end; row++)
				cb_rankk_cell(job, job->alpha, job->beta, row, col);
		}
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_device_rankk(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

static cublasStatus_t
rankk_execute(cublasHandle_t handle, struct cb_rankk_job *job,
    const struct cb_memory_region *alpha, const struct cb_memory_region *beta,
    const struct cb_memory_region *c)
{
	const bool readable = rankk_input_readable(job, c);
	const cudaDataType_t scales = cb_rankk_scale_type(job);

	if (handle->pointer_mode == CUBLAS_POINTER_MODE_HOST) {
		job->alpha = cb_vector_value_at((const void *)alpha->first, scales, 0);
		if (!readable && !cb_rankk_scalar_zero(job->alpha))
			return (CUBLAS_STATUS_INVALID_VALUE);
		job->beta = cb_vector_value_at((const void *)beta->first, scales, 0);
	} else {
#ifdef CB_HAVE_DEVICE
		if (handle->backend == &cb_backend_host)
			return (CUBLAS_STATUS_NOT_SUPPORTED);
		const cublasStatus_t status = rankk_device_scales(handle, job,
		    alpha, beta, c, readable);

		if (status != CUBLAS_STATUS_SUCCESS)
			return (status);
#else
		return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
	}
	return (rankk_dispatch(handle, job));
}

static cublasStatus_t
rankk(cublasHandle_t handle, const void *alpha, const void *beta,
    struct cb_rankk_job *job)
{
	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!rankk_shape_valid(job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	const size_t width = cb_vector_width(job->type);
	const size_t scale_width = cb_vector_width(cb_rankk_scale_type(job));
	const struct cb_memory_region alpha_region = rankk_region(alpha, 1, 1, 1, scale_width);
	const struct cb_memory_region beta_region = rankk_region(beta, 1, 1, 1, scale_width);

	if (!cb_memory_region_fits(&alpha_region) || !cb_memory_region_fits(&beta_region))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->n == 0)
		return (CUBLAS_STATUS_SUCCESS);

	const struct cb_memory_region c = rankk_region(job->c, job->n, job->n,
	    job->ldc, width);

	if (!cb_memory_region_fits(&c))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (rankk_execute(handle, job, &alpha_region, &beta_region, &c));
}

#define CB_RANKK(NAME, TYPE, HERMITIAN)                                              \
cublasStatus_t                                                            \
cb_impl_ ## NAME(const struct cb_args_ ## NAME *args)                      \
{                                                                         \
	struct cb_rankk_job job = {                                       \
		.a = args->A, .c = args->C, .n = args->n, .k = args->k,     \
		.lda = args->lda, .ldc = args->ldc, .type = TYPE,            \
		.uplo = args->uplo, .trans = args->trans,                   \
		.hermitian = HERMITIAN                                    \
	};                                                                \
	return (rankk(args->handle, args->alpha, args->beta, &job));       \
}

CB_RANKK(cublasSsyrk_v2, CUDA_R_32F, false)
CB_RANKK(cublasDsyrk_v2, CUDA_R_64F, false)
CB_RANKK(cublasCsyrk_v2, CUDA_C_32F, false)
CB_RANKK(cublasZsyrk_v2, CUDA_C_64F, false)
CB_RANKK(cublasCherk_v2, CUDA_C_32F, true)
CB_RANKK(cublasZherk_v2, CUDA_C_64F, true)
#undef CB_RANKK

cublasStatus_t
cb_impl_cublasCsyrkEx(const struct cb_args_cublasCsyrkEx *args)
{
	if (!cb_handle_valid(args->handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if ((args->Atype != CUDA_C_32F && args->Atype != CUDA_C_8I) ||
	    args->Ctype != CUDA_C_32F)
		return (CUBLAS_STATUS_INVALID_VALUE);

	struct cb_rankk_job job = {
		.a = args->A, .c = args->C, .n = args->n, .k = args->k,
		.lda = args->lda, .ldc = args->ldc, .type = CUDA_C_32F,
		.uplo = args->uplo, .trans = args->trans,
		.packed_complex_input = args->Atype == CUDA_C_8I
	};
	return (rankk(args->handle, args->alpha, args->beta, &job));
}
