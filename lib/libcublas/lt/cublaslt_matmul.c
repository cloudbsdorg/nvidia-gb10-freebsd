/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "cublas_api_args.h"
#include "cublaslt_internal.h"
#include "cublaslt_narrow.h"
#include "../cublas_internal.h"

#define READ_ATTRIBUTE(dst, object, slot) \
	memcpy(&(dst), (object)->attr[(slot)], sizeof(dst))

/* Identifiers for the workspace-free native algorithms. */
#define CBLT_ALGO_FP8 UINT64_C(0x43424c5446503801)
#define CBLT_ALGO_FP4 UINT64_C(0x43424c5446503401)

enum narrow_algo_word { CBLT_ALGO_KERNEL, CBLT_ALGO_OUTPUT, CBLT_ALGO_BINDING };

/*
 * Earlier heuristic tokens carried only the kernel tag. New tokens bind the
 * output type as well so Check can detect a change to the initialized tuple.
 */
static const cublasLtMatmulAlgo_t legacy_narrow_algos[CBLT_INPUT_COUNT] = {
	[CBLT_INPUT_FP8] = { .data = { [CBLT_ALGO_KERNEL] = CBLT_ALGO_FP8 } },
	[CBLT_INPUT_FP4] = { .data = { [CBLT_ALGO_KERNEL] = CBLT_ALGO_FP4 } }
};

enum { CBLT_ALGO_BOUND = 1 };

/* No scratch space is needed. The host fallback has no GPU occupancy. */
enum { CBLT_NARROW_WORKSPACE_BYTES = 0, CBLT_HOST_WAVES = 0 };

enum matrix_operand { MATRIX_A, MATRIX_B, MATRIX_C, MATRIX_D, MATRIX_COUNT };

static cublasLtMatmulAlgo_t
narrow_algo_make(enum cblt_narrow_input input, int32_t output)
{
	cublasLtMatmulAlgo_t algo = legacy_narrow_algos[input];

	algo.data[CBLT_ALGO_OUTPUT] = (uint64_t)output;
	algo.data[CBLT_ALGO_BINDING] = CBLT_ALGO_BOUND;
	return (algo);
}

static enum cblt_narrow_input
narrow_input_type(int32_t type)
{
	return (type == CUDA_R_4F_E2M1 ? CBLT_INPUT_FP4 : CBLT_INPUT_FP8);
}

enum narrow_backend { NARROW_UNAVAILABLE, NARROW_HOST, NARROW_DEVICE };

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
narrow_compute_supported(int32_t compute, int32_t scale)
{
	return (compute == CUBLAS_COMPUTE_32F && scale == CUDA_R_32F);
}

static bool
narrow_desc_supported(cublasLtMatmulDesc_t desc)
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
	return (narrow_compute_supported(compute, scale) &&
	    pointer_mode == CUBLAS_POINTER_MODE_HOST && ta == CUBLAS_OP_T &&
	    tb == CUBLAS_OP_N && tc == CUBLAS_OP_N &&
	    fill == CUBLAS_FILL_MODE_FULL && epilogue == CUBLASLT_EPILOGUE_DEFAULT &&
	    d_scale == NULL && amax == NULL);
}

static bool
narrow_types_supported(int32_t a, int32_t b, int32_t c, int32_t d)
{
	if (a != b || c != d)
		return (false);
	if (a == CUDA_R_8F_E4M3)
		return (d == CUDA_R_32F || d == CUDA_R_16BF);
	if (a == CUDA_R_4F_E2M1)
		return (d == CUDA_R_32F || d == CUDA_R_16BF || d == CUDA_R_16F);
	return (false);
}

static bool
narrow_operands_live(cublasLtMatmulDesc_t desc,
    const cublasLtMatrixLayout_t layouts[MATRIX_COUNT])
{
	if (!cblt_object_live(desc, CBLT_DESC_MAGIC))
		return (false);
	for (size_t i = 0; i < MATRIX_COUNT; i++)
		if (!cblt_object_live(layouts[i], CBLT_LAYOUT_MAGIC))
			return (false);
	return (true);
}

static bool
narrow_algo_matches(const cublasLtMatmulAlgo_t *algo,
    enum cblt_narrow_input input, int32_t output_type)
{
	const cublasLtMatmulAlgo_t bound = narrow_algo_make(input, output_type);

	return (memcmp(algo, &bound, sizeof(bound)) == 0 ||
	    memcmp(algo, &legacy_narrow_algos[input], sizeof(bound)) == 0);
}

static bool
narrow_algo_matches_desc(const cublasLtMatmulAlgo_t *algo,
    cublasLtMatmulDesc_t desc, const cublasLtMatrixLayout_t layouts[MATRIX_COUNT])
{
	const int32_t input = layouts[MATRIX_A]->info.type;
	const int32_t output = layouts[MATRIX_D]->info.type;
	int32_t compute, scale;

	READ_ATTRIBUTE(compute, desc, CUBLASLT_MATMUL_DESC_COMPUTE_TYPE);
	READ_ATTRIBUTE(scale, desc, CUBLASLT_MATMUL_DESC_SCALE_TYPE);
	return (narrow_compute_supported(compute, scale) &&
	    narrow_types_supported(input, layouts[MATRIX_B]->info.type,
	    layouts[MATRIX_C]->info.type, output) &&
	    narrow_algo_matches(algo, narrow_input_type(input), output));
}

static cublasStatus_t
narrow_layouts_check(const cublasLtMatrixLayout_t layouts[MATRIX_COUNT])
{
	const struct cblt_matrix_info *a = &layouts[MATRIX_A]->info;
	const struct cblt_matrix_info *b = &layouts[MATRIX_B]->info;
	const struct cblt_matrix_info *c = &layouts[MATRIX_C]->info;
	const struct cblt_matrix_info *d = &layouts[MATRIX_D]->info;

	if (!narrow_types_supported(a->type, b->type, c->type, d->type))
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

static enum cb_dtype
narrow_output_type(int32_t type)
{
	if (type == CUDA_R_32F)
		return (CB_F32);
	if (type == CUDA_R_16F)
		return (CB_F16);
	return (CB_BF16);
}

static bool
fp4_aligned(const void *p)
{
	return ((uintptr_t)p % CBLT_FP4_ALIGNMENT == 0);
}

static bool
fp4_scale_extent_valid(size_t outer, size_t inner_tiles)
{
	const size_t outer_tiles = 1 + (outer - 1) / CBLT_FP4_TILE_OUTER;

	return (outer_tiles <= SIZE_MAX / CBLT_FP4_TILE_BYTES / inner_tiles);
}

static bool
fp4_geometry_valid(const struct cblt_narrow_job *job)
{
	const size_t packed_align = CBLT_FP4_ALIGNMENT * CBLT_E2M1_PER_BYTE;
	const size_t output_align = CBLT_FP4_ALIGNMENT / cb_dtype_size(job->output);
	const size_t k_tiles = cblt_fp4_k_tiles(job->k);

	return (job->lda % packed_align == 0 && job->ldb % packed_align == 0 &&
	    job->ldc % output_align == 0 && job->ldd % output_align == 0 &&
	    fp4_scale_extent_valid(job->m, k_tiles) &&
	    fp4_scale_extent_valid(job->n, k_tiles));
}

static cublasStatus_t
narrow_scales_check(const struct cblt_narrow_job *job,
    cublasLtMatmulDesc_t desc)
{
	int32_t mode_a, mode_b;

	READ_ATTRIBUTE(mode_a, desc, CUBLASLT_MATMUL_DESC_A_SCALE_MODE);
	READ_ATTRIBUTE(mode_b, desc, CUBLASLT_MATMUL_DESC_B_SCALE_MODE);
	if (job->input == CBLT_INPUT_FP8) {
		if (mode_a != CUBLASLT_MATMUL_MATRIX_SCALE_SCALAR_32F ||
		    mode_b != CUBLASLT_MATMUL_MATRIX_SCALE_SCALAR_32F)
			return (CUBLAS_STATUS_NOT_SUPPORTED);
		return (CUBLAS_STATUS_SUCCESS);
	}
	if (mode_a != CUBLASLT_MATMUL_MATRIX_SCALE_VEC16_UE4M3 ||
	    mode_b != CUBLASLT_MATMUL_MATRIX_SCALE_VEC16_UE4M3 ||
	    job->scale_c != NULL)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	if (job->scale_a == NULL || job->scale_b == NULL ||
	    !fp4_aligned(job->scale_a) || !fp4_aligned(job->scale_b) ||
	    !fp4_geometry_valid(job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
narrow_plan(struct cblt_narrow_job *job, cublasLtMatmulDesc_t desc,
    cublasLtMatrixLayout_t a, cublasLtMatrixLayout_t b,
    cublasLtMatrixLayout_t c, cublasLtMatrixLayout_t d,
    const cublasLtMatmulAlgo_t *algo)
{
	const cublasLtMatrixLayout_t layouts[MATRIX_COUNT] = {
	    [MATRIX_A] = a, [MATRIX_B] = b, [MATRIX_C] = c, [MATRIX_D] = d
	};
	cublasStatus_t status;

	if (!narrow_operands_live(desc, layouts) ||
	    (algo != NULL && !narrow_algo_matches_desc(algo, desc, layouts)))
		return (CUBLAS_STATUS_INVALID_VALUE);
	status = narrow_layouts_check(layouts);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	if (!narrow_desc_supported(desc))
		return (CUBLAS_STATUS_NOT_SUPPORTED);

	job->m = d->info.rows;
	job->n = d->info.cols;
	job->k = a->info.rows;
	job->lda = a->info.ld;
	job->ldb = b->info.ld;
	job->ldc = c->info.ld;
	job->ldd = d->info.ld;
	job->output = narrow_output_type(d->info.type);
	job->input = narrow_input_type(a->info.type);
	READ_ATTRIBUTE(job->scale_a, desc, CUBLASLT_MATMUL_DESC_A_SCALE_POINTER);
	READ_ATTRIBUTE(job->scale_b, desc, CUBLASLT_MATMUL_DESC_B_SCALE_POINTER);
	READ_ATTRIBUTE(job->scale_c, desc, CUBLASLT_MATMUL_DESC_C_SCALE_POINTER);
	return (narrow_scales_check(job, desc));
}

static enum narrow_backend
narrow_select_backend(void)
{
	const char *backend = getenv(CB_BACKEND_ENV);

	if (backend != NULL && strcmp(backend, CB_BACKEND_HOST) == 0)
		return (NARROW_HOST);
#ifdef CB_HAVE_DEVICE
	if (backend == NULL || *backend == '\0' ||
	    strcmp(backend, CB_BACKEND_DEVICE) == 0)
		return (NARROW_DEVICE);
#endif
	return (NARROW_UNAVAILABLE);
}

cublasStatus_t
cb_impl_cublasLtMatmulAlgoGetIds(
    const struct cb_args_cublasLtMatmulAlgoGetIds *a)
{
	if (!cblt_handle_valid(a->lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (a->requestedAlgoCount <= 0 || a->algoIdsArray == NULL ||
	    a->returnAlgoCount == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*a->returnAlgoCount = 0;
	if (narrow_compute_supported(a->computeType, a->scaleType) &&
	    narrow_types_supported(a->Atype, a->Btype, a->Ctype,
	    a->Dtype)) {
		a->algoIdsArray[0] = narrow_input_type(a->Atype);
		*a->returnAlgoCount = 1;
	}
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cb_impl_cublasLtMatmulAlgoInit(
    const struct cb_args_cublasLtMatmulAlgoInit *a)
{
	if (!cblt_handle_valid(a->lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (a->algo == NULL || a->algoId < 0 ||
	    a->algoId >= CBLT_INPUT_COUNT)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (!narrow_compute_supported(a->computeType, a->scaleType) ||
	    !narrow_types_supported(a->Atype, a->Btype, a->Ctype, a->Dtype) ||
	    a->algoId != (int)narrow_input_type(a->Atype))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	*a->algo = narrow_algo_make(narrow_input_type(a->Atype), a->Dtype);
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
narrow_waves(const struct cblt_narrow_job *job, float *waves)
{
	switch (narrow_select_backend()) {
	case NARROW_HOST:
		*waves = CBLT_HOST_WAVES;
		return (CUBLAS_STATUS_SUCCESS);
	case NARROW_DEVICE:
#ifdef CB_HAVE_DEVICE
		return (cblt_narrow_device_waves(job, waves));
#else
		break;
#endif
	case NARROW_UNAVAILABLE:
		break;
	}
	(void)job;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cublasLtMatmulAlgoCheck(cublasLtHandle_t lightHandle,
    cublasLtMatmulDesc_t operationDesc, cublasLtMatrixLayout_t Adesc,
    cublasLtMatrixLayout_t Bdesc, cublasLtMatrixLayout_t Cdesc,
    cublasLtMatrixLayout_t Ddesc, const cublasLtMatmulAlgo_t *algo,
    cublasLtMatmulHeuristicResult_t *result)
{
	struct cblt_narrow_job job;
	cublasStatus_t status;
	float waves;

	if (!cblt_handle_valid(lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (algo == NULL || result == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	status = narrow_plan(&job, operationDesc, Adesc, Bdesc, Cdesc, Ddesc,
	    algo);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	status = narrow_waves(&job, &waves);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);

	result->workspaceSize = CBLT_NARROW_WORKSPACE_BYTES;
	result->wavesCount = waves;
	result->state = CUBLAS_STATUS_SUCCESS;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cb_impl_cublasLtMatmulAlgoGetHeuristic(
    const struct cb_args_cublasLtMatmulAlgoGetHeuristic *a)
{
	struct cblt_narrow_job job;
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
	status = narrow_plan(&job, a->operationDesc, a->Adesc, a->Bdesc,
	    a->Cdesc, a->Ddesc, NULL);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	if (narrow_select_backend() == NARROW_UNAVAILABLE)
		return (CUBLAS_STATUS_NOT_SUPPORTED);

	a->heuristicResultsArray[0] = (cublasLtMatmulHeuristicResult_t){
	    .algo = narrow_algo_make(job.input, a->Ddesc->info.type),
	    .state = CUBLAS_STATUS_SUCCESS
	};
	*a->returnAlgoCount = 1;
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
narrow_dispatch(const struct cblt_narrow_job *job, cudaStream_t stream)
{
	const enum narrow_backend backend = narrow_select_backend();

	if (backend == NARROW_HOST) {
		for (size_t col = 0; col < job->n; col++)
			for (size_t row = 0; row < job->m; row++)
				cblt_narrow_cell(job, row, col);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	if (backend == NARROW_DEVICE)
		return (cblt_narrow_device(job, stream));
#else
	(void)stream;
#endif
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

static bool
narrow_buffers_valid(const struct cb_args_cublasLtMatmul *a,
    const struct cblt_narrow_job *job)
{
	if (a->alpha == NULL || a->beta == NULL || a->A == NULL ||
	    a->B == NULL || a->C == NULL || a->D == NULL ||
	    (a->C == a->D && job->ldc != job->ldd))
		return (false);
	if (job->input == CBLT_INPUT_FP4)
		return (fp4_aligned(a->A) && fp4_aligned(a->B) &&
		    fp4_aligned(a->C) && fp4_aligned(a->D));
	return (true);
}

cublasStatus_t
cb_impl_cublasLtMatmul(const struct cb_args_cublasLtMatmul *a)
{
	struct cblt_narrow_job job;
	cublasStatus_t status;

	if (!cblt_handle_valid(a->lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	status = narrow_plan(&job, a->computeDesc, a->Adesc, a->Bdesc,
	    a->Cdesc, a->Ddesc, NULL);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	if (!narrow_buffers_valid(a, &job) ||
	    (a->algo != NULL && !narrow_algo_matches(a->algo, job.input,
	    a->Ddesc->info.type)) ||
	    (a->workspaceSizeInBytes != 0 && (a->workspace == NULL ||
	    (uintptr_t)a->workspace % CBLT_WORKSPACE_ALIGNMENT != 0)))
		return (CUBLAS_STATUS_INVALID_VALUE);

	job.a = a->A;
	job.b = a->B;
	job.c = a->C;
	job.d = a->D;
	memcpy(&job.alpha, a->alpha, sizeof(job.alpha));
	memcpy(&job.beta, a->beta, sizeof(job.beta));
	return (narrow_dispatch(&job, a->stream));
}
