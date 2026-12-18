/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_check.h"
#include "cublas_internal.h"

struct cb_grouped_gemm {
	struct cb_gemm base;
	const cublasOperation_t *ta, *tb;
	const int *m, *n, *k, *lda, *ldb, *ldc, *sizes;
	const unsigned char *alpha, *beta;
	int count;
};

/* The grouped API has its own storage table and accepts only real types. */
static size_t
group_scale_size(const struct cb_gemm *g)
{
	if (g->at != g->bt || g->at != g->ct)
		return (0);

	switch (g->compute) {
	case CUBLAS_COMPUTE_32F:
		return (g->at == CUDA_R_16F || g->at == CUDA_R_16BF ||
		    g->at == CUDA_R_32F ? sizeof(float) : 0);
	case CUBLAS_COMPUTE_32F_PEDANTIC:
	case CUBLAS_COMPUTE_32F_FAST_TF32:
		return (g->at == CUDA_R_32F ? sizeof(float) : 0);
	case CUBLAS_COMPUTE_64F:
	case CUBLAS_COMPUTE_64F_PEDANTIC:
		return (g->at == CUDA_R_64F ? sizeof(double) : 0);
	default:
		return (0);
	}
}

/* Check the entire byte span before deriving any individual address. */
static bool
array_fits(const void *base, size_t count, size_t element_size)
{
	return (base != NULL && count <= PTRDIFF_MAX / element_size &&
	    count <= (UINTPTR_MAX - (uintptr_t)base) / element_size);
}

static bool
group_metadata_fits(const struct cb_grouped_gemm *g, size_t scale_size)
{
	const int *const dimensions[] = {
		g->m, g->n, g->k, g->lda, g->ldb, g->ldc, g->sizes
	};

	for (size_t i = 0; i < sizeof(dimensions) / sizeof(dimensions[0]); i++)
		if (!array_fits(dimensions[i], g->count, sizeof(*dimensions[i])))
			return (false);

	return (array_fits(g->ta, g->count, sizeof(*g->ta)) &&
	    array_fits(g->tb, g->count, sizeof(*g->tb)) &&
	    array_fits(g->alpha, g->count, scale_size) &&
	    array_fits(g->beta, g->count, scale_size));
}

/* The pointer tables are device allocations in the native backend. Advance
 * their addresses without inspecting their elements. */
static struct cb_gemm
group_request(const struct cb_grouped_gemm *g, int i, size_t offset,
    size_t scale_size)
{
	struct cb_gemm out = g->base;

	out.ta = g->ta[i];
	out.tb = g->tb[i];
	out.m = g->m[i];
	out.n = g->n[i];
	out.k = g->k[i];
	out.lda = g->lda[i];
	out.ldb = g->ldb[i];
	out.ldc = g->ldc[i];
	out.batch = g->sizes[i];
	out.alpha = g->alpha + (size_t)i * scale_size;
	out.beta = g->beta + (size_t)i * scale_size;
	out.Aarr = (const void *const *)((uintptr_t)g->base.Aarr +
	    offset * sizeof(*g->base.Aarr));
	out.Barr = (const void *const *)((uintptr_t)g->base.Barr +
	    offset * sizeof(*g->base.Barr));
	out.Carr = (void *const *)((uintptr_t)g->base.Carr +
	    offset * sizeof(*g->base.Carr));
	return (out);
}

/* Each column-major matrix must fit a byte span within one address space. */
static bool
matrix_span_fits(int rows, int cols, int ld, size_t element_size)
{
	if (rows == 0 || cols == 0)
		return (true);
	return ((uint64_t)(cols - 1) * ld + rows <= PTRDIFF_MAX / element_size);
}

static bool
group_matrices_fit(const struct cb_gemm *g, const struct cb_job *job)
{
	bool an = g->ta == CUBLAS_OP_N, bn = g->tb == CUBLAS_OP_N;

	return (matrix_span_fits(an ? g->m : g->k, an ? g->k : g->m,
	    g->lda, cb_dtype_size(job->adt)) &&
	    matrix_span_fits(bn ? g->k : g->n, bn ? g->n : g->k,
	    g->ldb, cb_dtype_size(job->bdt)) &&
	    matrix_span_fits(g->m, g->n, g->ldc, cb_dtype_size(job->cdt)));
}

static cublasStatus_t
group_preflight(const struct cb_grouped_gemm *g, size_t scale_size)
{
	/* Pointer-array lengths count problems, not groups. */
	const size_t max_problems = PTRDIFF_MAX / sizeof(void *);
	size_t offset = 0;

	for (int i = 0; i < g->count; i++) {
		struct cb_gemm request;
		struct cb_job job;
		cublasStatus_t status;
		size_t end;

		if (g->sizes[i] < 0 || (size_t)g->sizes[i] > max_problems - offset)
			return (CUBLAS_STATUS_INVALID_VALUE);
		end = offset + (size_t)g->sizes[i];
		if (end != 0 &&
		    (!array_fits(g->base.Aarr, end, sizeof(*g->base.Aarr)) ||
		    !array_fits(g->base.Barr, end, sizeof(*g->base.Barr)) ||
		    !array_fits(g->base.Carr, end, sizeof(*g->base.Carr))))
			return (CUBLAS_STATUS_INVALID_VALUE);

		request = group_request(g, i, offset, scale_size);
		status = cb_gemm_check(&request, &job);
		if (status != CUBLAS_STATUS_SUCCESS)
			return (status);
		if (!job.empty && !group_matrices_fit(&request, &job))
			return (CUBLAS_STATUS_INVALID_VALUE);
		if (!job.empty && g->base.h->backend == &cb_backend_device &&
		    !cb_device_gemm_columns_fit(request.n))
			return (CUBLAS_STATUS_NOT_SUPPORTED);
		offset = end;
	}
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cb_impl_cublasGemmGroupedBatchedEx(
    const struct cb_args_cublasGemmGroupedBatchedEx *args)
{
	struct cb_grouped_gemm g = {
		.base = {
			.h = args->handle, .form = CB_FORM_POINTERS, .ex = true,
			.at = args->Atype, .bt = args->Btype, .ct = args->Ctype,
			.compute = args->computeType, .algo = CUBLAS_GEMM_DEFAULT,
			.Aarr = args->Aarray, .Barr = args->Barray, .Carr = args->Carray
		},
		.ta = args->transa_array, .tb = args->transb_array,
		.m = args->m_array, .n = args->n_array, .k = args->k_array,
		.lda = args->lda_array, .ldb = args->ldb_array, .ldc = args->ldc_array,
		.sizes = args->group_size, .alpha = args->alpha_array,
		.beta = args->beta_array,
		.count = args->group_count
	};
	cublasStatus_t status;
	size_t scale_size, offset = 0;

	if (!cb_handle_valid(g.base.h))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (g.count < 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (g.base.h->pointer_mode != CUBLAS_POINTER_MODE_HOST)
		return (CUBLAS_STATUS_NOT_SUPPORTED);

	scale_size = group_scale_size(&g.base);
	if (scale_size == 0)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	if (!group_metadata_fits(&g, scale_size))
		return (CUBLAS_STATUS_INVALID_VALUE);

	/* Both FP64 modes use the typed double request and its default
	 * algorithm. Generic GemmEx has a separate public type table. */
	if (g.base.at == CUDA_R_64F) {
		g.base.ex = false;
		g.base.compute = CUBLAS_COMPUTE_64F;
	}

	status = group_preflight(&g, scale_size);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);

	for (int i = 0; i < g.count; i++) {
		struct cb_gemm request = group_request(&g, i, offset, scale_size);

		status = cb_gemm_run(&request);
		if (status != CUBLAS_STATUS_SUCCESS)
			return (status);
		offset += (size_t)request.batch;
	}
	return (CUBLAS_STATUS_SUCCESS);
}
