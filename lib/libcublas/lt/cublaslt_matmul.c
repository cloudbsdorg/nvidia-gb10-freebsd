/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "cublas_api_args.h"
#include "cublaslt_internal.h"
#include "cublaslt_fp8.h"
#include "../cublas_internal.h"

#define READ_ATTRIBUTE(dst, object, slot) \
	memcpy(&(dst), (object)->attr[(slot)], sizeof(dst))

/* Identifier for the workspace-free native FP8 algorithm. */
#define CBLT_ALGO_FP8 UINT64_C(0x43424c5446503801)

static const cublasLtMatmulAlgo_t fp8_algo = { .data = { CBLT_ALGO_FP8 } };

enum matrix_operand { MATRIX_A, MATRIX_B, MATRIX_C, MATRIX_D, MATRIX_COUNT };

enum fp8_backend { FP8_UNAVAILABLE, FP8_HOST, FP8_DEVICE };

/* Alignment of caller-provided workspace required by cuBLASLt. */
#define CBLT_WORKSPACE_ALIGNMENT 256

static bool
matrix_extent_valid(const struct cblt_matrix_info *m)
{
	/* Bound every typed element and byte offset, including padding. */
	const uint64_t offset_limit = LLONG_MAX / sizeof(float);

	return (m->rows != 0 && m->cols != 0 && m->ld > 0 &&
	    (uint64_t)m->ld >= m->rows &&
	    m->cols <= offset_limit / (uint64_t)m->ld);
}

static bool
fp8_desc_supported(cublasLtMatmulDesc_t desc)
{
	int32_t compute, scale, pointer_mode, ta, tb, tc, fill;
	uint32_t epilogue;
	const void *d_scale, *amax;

	READ_ATTRIBUTE(compute, desc, CUBLASLT_MATMUL_DESC_COMPUTE_TYPE);
	READ_ATTRIBUTE(scale, desc, CUBLASLT_MATMUL_DESC_SCALE_TYPE);
	READ_ATTRIBUTE(pointer_mode, desc, CUBLASLT_MATMUL_DESC_POINTER_MODE);
	READ_ATTRIBUTE(ta, desc, CUBLASLT_MATMUL_DESC_TRANSA);
	READ_ATTRIBUTE(tb, desc, CUBLASLT_MATMUL_DESC_TRANSB);
	READ_ATTRIBUTE(tc, desc, CUBLASLT_MATMUL_DESC_TRANSC);
	READ_ATTRIBUTE(fill, desc, CUBLASLT_MATMUL_DESC_FILL_MODE);
	READ_ATTRIBUTE(epilogue, desc, CUBLASLT_MATMUL_DESC_EPILOGUE);
	READ_ATTRIBUTE(d_scale, desc, CUBLASLT_MATMUL_DESC_D_SCALE_POINTER);
	READ_ATTRIBUTE(amax, desc, CUBLASLT_MATMUL_DESC_AMAX_D_POINTER);
	return (compute == CUBLAS_COMPUTE_32F && scale == CUDA_R_32F &&
	    pointer_mode == CUBLAS_POINTER_MODE_HOST && ta == CUBLAS_OP_T &&
	    tb == CUBLAS_OP_N && tc == CUBLAS_OP_N &&
	    fill == CUBLAS_FILL_MODE_FULL && epilogue == CUBLASLT_EPILOGUE_DEFAULT &&
	    d_scale == NULL && amax == NULL);
}

static cublasStatus_t
fp8_layouts_check(const cublasLtMatrixLayout_t layouts[MATRIX_COUNT])
{
	for (size_t i = 0; i < MATRIX_COUNT; i++)
		if (!cblt_object_live(layouts[i], CBLT_LAYOUT_MAGIC))
			return (CUBLAS_STATUS_INVALID_VALUE);
	const struct cblt_matrix_info *a = &layouts[MATRIX_A]->info;
	const struct cblt_matrix_info *b = &layouts[MATRIX_B]->info;
	const struct cblt_matrix_info *c = &layouts[MATRIX_C]->info;
	const struct cblt_matrix_info *d = &layouts[MATRIX_D]->info;

	/* Keep the fallback for ordinary GEMM and other narrow formats. */
	if (a->type != CUDA_R_8F_E4M3 || b->type != CUDA_R_8F_E4M3 ||
	    c->type != d->type ||
	    (d->type != CUDA_R_32F && d->type != CUDA_R_16BF))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	for (size_t i = 0; i < MATRIX_COUNT; i++) {
		const struct cblt_matrix_info *m = &layouts[i]->info;

		if (m->order != CUBLASLT_ORDER_COL || m->batch != 1 ||
		    m->plane != 0)
			return (CUBLAS_STATUS_NOT_SUPPORTED);
		if (!matrix_extent_valid(m))
			return (CUBLAS_STATUS_INVALID_VALUE);
	}
	if (a->rows != b->rows || a->cols != d->rows || b->cols != d->cols ||
	    c->rows != d->rows || c->cols != d->cols)
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
fp8_plan(struct cblt_fp8_job *job, cublasLtMatmulDesc_t desc,
    cublasLtMatrixLayout_t a, cublasLtMatrixLayout_t b,
    cublasLtMatrixLayout_t c, cublasLtMatrixLayout_t d)
{
	const cublasLtMatrixLayout_t layouts[MATRIX_COUNT] = {
	    [MATRIX_A] = a, [MATRIX_B] = b, [MATRIX_C] = c, [MATRIX_D] = d
	};
	cublasStatus_t status;

	if (!cblt_object_live(desc, CBLT_DESC_MAGIC))
		return (CUBLAS_STATUS_INVALID_VALUE);
	status = fp8_layouts_check(layouts);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	if (!fp8_desc_supported(desc))
		return (CUBLAS_STATUS_NOT_SUPPORTED);

	job->m = d->info.rows;
	job->n = d->info.cols;
	job->k = a->info.rows;
	job->lda = a->info.ld;
	job->ldb = b->info.ld;
	job->ldc = c->info.ld;
	job->ldd = d->info.ld;
	job->output = d->info.type == CUDA_R_32F ? CB_F32 : CB_BF16;
	READ_ATTRIBUTE(job->scale_a, desc, CUBLASLT_MATMUL_DESC_A_SCALE_POINTER);
	READ_ATTRIBUTE(job->scale_b, desc, CUBLASLT_MATMUL_DESC_B_SCALE_POINTER);
	READ_ATTRIBUTE(job->scale_c, desc, CUBLASLT_MATMUL_DESC_C_SCALE_POINTER);
	return (CUBLAS_STATUS_SUCCESS);
}

static enum fp8_backend
fp8_select_backend(void)
{
	const char *backend = getenv(CB_BACKEND_ENV);

	if (backend != NULL && strcmp(backend, CB_BACKEND_HOST) == 0)
		return (FP8_HOST);
#ifdef CB_HAVE_DEVICE
	if (backend == NULL || *backend == '\0' ||
	    strcmp(backend, CB_BACKEND_DEVICE) == 0)
		return (FP8_DEVICE);
#endif
	return (FP8_UNAVAILABLE);
}

cublasStatus_t
cb_impl_cublasLtMatmulAlgoGetHeuristic(
    const struct cb_args_cublasLtMatmulAlgoGetHeuristic *a)
{
	struct cblt_fp8_job job;
	cublasStatus_t status;
	uint32_t search;

	if (!cblt_handle_valid(a->lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (a->returnAlgoCount == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*a->returnAlgoCount = 0;
	if (a->requestedAlgoCount < 1 || a->heuristicResultsArray == NULL ||
	    !cblt_object_live(a->preference, CBLT_PREF_MAGIC))
		return (CUBLAS_STATUS_INVALID_VALUE);
	READ_ATTRIBUTE(search, a->preference, CUBLASLT_MATMUL_PREF_SEARCH_MODE);
	if (search != CUBLASLT_SEARCH_BEST_FIT)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	status = fp8_plan(&job, a->operationDesc, a->Adesc, a->Bdesc,
	    a->Cdesc, a->Ddesc);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	if (fp8_select_backend() == FP8_UNAVAILABLE)
		return (CUBLAS_STATUS_NOT_SUPPORTED);

	a->heuristicResultsArray[0] = (cublasLtMatmulHeuristicResult_t){
	    .algo = fp8_algo, .state = CUBLAS_STATUS_SUCCESS
	};
	*a->returnAlgoCount = 1;
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
fp8_dispatch(const struct cblt_fp8_job *job, cudaStream_t stream)
{
	const enum fp8_backend backend = fp8_select_backend();

	if (backend == FP8_HOST) {
		for (size_t col = 0; col < job->n; col++)
			for (size_t row = 0; row < job->m; row++)
				cblt_fp8_cell(job, row, col);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	if (backend == FP8_DEVICE)
		return (cblt_fp8_device(job, stream));
#else
	(void)stream;
#endif
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cb_impl_cublasLtMatmul(const struct cb_args_cublasLtMatmul *a)
{
	struct cblt_fp8_job job;
	cublasStatus_t status;

	if (!cblt_handle_valid(a->lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	status = fp8_plan(&job, a->computeDesc, a->Adesc, a->Bdesc,
	    a->Cdesc, a->Ddesc);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	if (a->alpha == NULL || a->beta == NULL || a->A == NULL ||
	    a->B == NULL || a->C == NULL || a->D == NULL ||
	    (a->C == a->D && job.ldc != job.ldd) ||
	    (a->workspaceSizeInBytes != 0 && (a->workspace == NULL ||
	    (uintptr_t)a->workspace % CBLT_WORKSPACE_ALIGNMENT != 0)) ||
	    (a->algo != NULL && memcmp(a->algo, &fp8_algo, sizeof(fp8_algo)) != 0))
		return (CUBLAS_STATUS_INVALID_VALUE);

	job.a = a->A;
	job.b = a->B;
	job.c = a->C;
	job.d = a->D;
	memcpy(&job.alpha, a->alpha, sizeof(job.alpha));
	memcpy(&job.beta, a->beta, sizeof(job.beta));
	return (fp8_dispatch(&job, a->stream));
}
