/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <cublasLt.h>

#define CHECK(condition) do {						\
	if (!(condition)) {						\
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,	\
		    #condition);					\
		exit(EXIT_FAILURE);					\
	}								\
} while (0)

/* Value outside both public attribute enumerations. */
#define UNKNOWN_ATTRIBUTE INT32_MAX
/* A nonzero workspace limit, passed as a 64-bit attribute. */
#define WORKSPACE_LIMIT UINT64_C(4096)

static void
check_desc(void)
{
	cublasLtMatmulDesc_t desc;
	cublasLtMatrixLayout_t layout;
	int32_t value;
	uint32_t epilogue;
	size_t written;
	int64_t oversized;
	const int32_t transpose = CUBLAS_OP_T;
	const int32_t untouched = -1;
	float scale;
	const void *scale_in = &scale;
	const void *scale_out = NULL;

	CHECK(cublasLtMatmulDescCreate(&desc, CUBLAS_COMPUTE_32F_PEDANTIC,
	    CUDA_R_32F) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_COMPUTE_TYPE, NULL, 0, &written) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(written == sizeof(value));
	CHECK(cublasLtMatmulDescGetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_COMPUTE_TYPE, &value, sizeof(value),
	    &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(value == CUBLAS_COMPUTE_32F_PEDANTIC);
	CHECK(written == sizeof(value));
	CHECK(cublasLtMatmulDescGetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_SCALE_TYPE, &value, sizeof(value), NULL) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(value == CUDA_R_32F);
	CHECK(cublasLtMatmulDescGetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    &value, sizeof(value), NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(value == CUBLAS_OP_N);
	CHECK(cublasLtMatmulDescGetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_FILL_MODE, &value, sizeof(value), NULL) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(value == CUBLAS_FILL_MODE_FULL);
	CHECK(cublasLtMatmulDescGetAttribute(desc, CUBLASLT_MATMUL_DESC_EPILOGUE,
	    &epilogue, sizeof(epilogue), NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(epilogue == CUBLASLT_EPILOGUE_DEFAULT);
	const int32_t new_compute = CUBLAS_COMPUTE_32F;
	CHECK(cublasLtMatmulDescSetAttribute(desc, CUBLASLT_MATMUL_DESC_COMPUTE_TYPE,
	    &new_compute, sizeof(new_compute)) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute(desc, CUBLASLT_MATMUL_DESC_COMPUTE_TYPE,
	    &value, sizeof(value), NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(value == new_compute);
	CHECK(cublasLtMatmulDescSetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    &transpose, sizeof(transpose)) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    &value, sizeof(value), NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(value == transpose);

	CHECK(cublasLtMatmulDescGetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_A_SCALE_POINTER, NULL, 0, &written) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(written == sizeof(scale_in));
	CHECK(cublasLtMatmulDescSetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_A_SCALE_POINTER, &scale_in, sizeof(scale_in)) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_A_SCALE_POINTER, &scale_out, sizeof(scale_out),
	    &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(written == sizeof(scale_in));
	CHECK(scale_out == scale_in);

	value = untouched;
	CHECK(cublasLtMatmulDescGetAttribute(NULL, CUBLASLT_MATMUL_DESC_TRANSA,
	    &value, sizeof(value), NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixLayoutCreate(&layout, CUDA_R_32F, 1, 1, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute((cublasLtMatmulDesc_t)layout,
	    CUBLASLT_MATMUL_DESC_TRANSA, &value, sizeof(value), NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixLayoutDestroy(layout) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute(desc, UNKNOWN_ATTRIBUTE,
	    &value, sizeof(value), NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulDescGetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    NULL, 0, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulDescGetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    NULL, sizeof(value), NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulDescGetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    &value, sizeof(int8_t), NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulDescGetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    &oversized, sizeof(oversized), NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(value == untouched);
	CHECK(cublasLtMatmulDescDestroy(desc) == CUBLAS_STATUS_SUCCESS);
}

static void
check_pref(void)
{
	cublasLtMatmulPreference_t pref;
	cublasLtMatmulDesc_t desc;
	const uint64_t workspace = WORKSPACE_LIMIT;
	const uint32_t mode = CUBLASLT_SEARCH_BEST_FIT;

	CHECK(cublasLtMatmulPreferenceCreate(&pref) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulPreferenceSetAttribute(pref,
	    CUBLASLT_MATMUL_PREF_SEARCH_MODE, &mode, sizeof(mode)) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulPreferenceSetAttribute(pref,
	    CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES, &workspace,
	    sizeof(workspace)) == CUBLAS_STATUS_SUCCESS);

	CHECK(cublasLtMatmulPreferenceSetAttribute(NULL,
	    CUBLASLT_MATMUL_PREF_SEARCH_MODE, &mode, sizeof(mode)) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulDescCreate(&desc, CUBLAS_COMPUTE_32F, CUDA_R_32F) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulPreferenceSetAttribute((cublasLtMatmulPreference_t)desc,
	    CUBLASLT_MATMUL_PREF_SEARCH_MODE, &mode, sizeof(mode)) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulDescDestroy(desc) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulPreferenceSetAttribute(pref, UNKNOWN_ATTRIBUTE,
	    &mode, sizeof(mode)) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulPreferenceSetAttribute(pref,
	    CUBLASLT_MATMUL_PREF_SEARCH_MODE, NULL, sizeof(mode)) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulPreferenceSetAttribute(pref,
	    CUBLASLT_MATMUL_PREF_SEARCH_MODE, &workspace, sizeof(workspace)) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulPreferenceSetAttribute(pref,
	    CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES, &mode, sizeof(mode)) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulPreferenceSetAttribute(pref,
	    CUBLASLT_MATMUL_PREF_SEARCH_MODE, &mode, 0) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulPreferenceDestroy(pref) == CUBLAS_STATUS_SUCCESS);
}

int
main(void)
{
	check_pref();
	check_desc();
	return (EXIT_SUCCESS);
}
