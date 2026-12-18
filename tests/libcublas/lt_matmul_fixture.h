/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef TEST_LIBCUBLAS_LT_MATMUL_FIXTURE_H_
#define TEST_LIBCUBLAS_LT_MATMUL_FIXTURE_H_

#include <stdio.h>
#include <stdlib.h>

#include <cublasLt.h>

#define CHECK(condition) do {                                           \
	if (!(condition)) {                                             \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,        \
		    #condition);                                        \
		exit(EXIT_FAILURE);                                      \
	}                                                               \
} while (0)

struct lt_fixture {
	cublasLtHandle_t handle;
	cublasLtMatmulDesc_t desc;
	cublasLtMatmulPreference_t pref;
	cublasLtMatrixLayout_t ad, bd;
	const void *a, *b;
};

struct lt_call {
	const void *alpha, *beta, *c;
	void *d;
	cublasLtMatrixLayout_t cd, dd;
	const cublasLtMatmulAlgo_t *algo;
	size_t workspace_size;
	cudaStream_t stream;
};

static inline void
lt_fixture_init(struct lt_fixture *f, const void *scale_a, const void *scale_b,
    const void *scale_c)
{
	const int32_t transpose = CUBLAS_OP_T;

	CHECK(cublasLtCreate(&f->handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescCreate(&f->desc, CUBLAS_COMPUTE_32F,
	    CUDA_R_32F) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulPreferenceCreate(&f->pref) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescSetAttribute(f->desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    &transpose, sizeof(transpose)) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescSetAttribute(f->desc,
	    CUBLASLT_MATMUL_DESC_A_SCALE_POINTER, &scale_a, sizeof(scale_a)) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescSetAttribute(f->desc,
	    CUBLASLT_MATMUL_DESC_B_SCALE_POINTER, &scale_b, sizeof(scale_b)) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescSetAttribute(f->desc,
	    CUBLASLT_MATMUL_DESC_C_SCALE_POINTER, &scale_c, sizeof(scale_c)) ==
	    CUBLAS_STATUS_SUCCESS);
}

static inline void
fp8_fixture_init(struct lt_fixture *f, int width, const void *scale_a,
    const void *scale_b, const void *scale_c)
{
	lt_fixture_init(f, scale_a, scale_b, scale_c);
	CHECK(cublasLtMatrixLayoutCreate(&f->ad, CUDA_R_8F_E4M3, width, width,
	    width) == CUBLAS_STATUS_SUCCESS);
	f->bd = f->ad;
}

static inline void
lt_fixture_destroy(const struct lt_fixture *f)
{
	if (f->bd != f->ad)
		CHECK(cublasLtMatrixLayoutDestroy(f->bd) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutDestroy(f->ad) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulPreferenceDestroy(f->pref) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescDestroy(f->desc) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtDestroy(f->handle) == CUBLAS_STATUS_SUCCESS);
}

static inline cublasStatus_t
lt_fixture_matmul(const struct lt_fixture *f, const struct lt_call *call)
{
	return (cublasLtMatmul(f->handle, f->desc, call->alpha, f->a, f->ad,
	    f->b, f->bd, call->beta, call->c, call->cd, call->d, call->dd,
	    call->algo, NULL, call->workspace_size, call->stream));
}

static inline cublasStatus_t
lt_fixture_heuristic(const struct lt_fixture *f, const struct lt_call *call,
    int requested, cublasLtMatmulHeuristicResult_t *result, int *found)
{
	return (cublasLtMatmulAlgoGetHeuristic(f->handle, f->desc, f->ad,
	    f->bd, call->cd, call->dd, f->pref, requested, result, found));
}

#endif
