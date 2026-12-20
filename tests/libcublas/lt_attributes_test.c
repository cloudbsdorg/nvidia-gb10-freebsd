/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cublasLt.h>

#define CHECK(condition) do {						\
	if (!(condition)) {						\
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,	\
		    #condition);					\
		exit(EXIT_FAILURE);					\
	}								\
} while (0)

/* Value outside the native descriptor attribute enumerations. */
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

typedef cublasStatus_t (*attribute_reader)(void *, int, void *, size_t,
    size_t *);

static cublasStatus_t
read_layout(void *layout, int attr, void *buf, size_t bytes, size_t *written)
{
	return (cublasLtMatrixLayoutGetAttribute(layout, attr, buf, bytes,
	    written));
}

static cublasStatus_t
read_preference(void *pref, int attr, void *buf, size_t bytes, size_t *written)
{
	return (cublasLtMatmulPreferenceGetAttribute(pref, attr, buf, bytes,
	    written));
}

static void
check_read(attribute_reader read, void *object, int attr, const void *expected,
    size_t width)
{
	unsigned char value[sizeof(uint64_t)];
	unsigned char untouched[sizeof(value)];
	size_t written;

	memset(untouched, UCHAR_MAX, sizeof(untouched));
	memcpy(value, untouched, sizeof(value));
	CHECK(read(object, attr, NULL, 0, &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(written == width);
	CHECK(read(object, attr, value, 0, &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(written == width);
	CHECK(memcmp(value, untouched, sizeof(value)) == 0);
	CHECK(read(object, attr, value, width, &written) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(written == width);
	CHECK(memcmp(value, expected, width) == 0);
	CHECK(memcmp(value + width, untouched + width, sizeof(value) - width) == 0);
	memcpy(value, untouched, sizeof(value));
	CHECK(read(object, attr, value, width, NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(value, expected, width) == 0);
	CHECK(memcmp(value + width, untouched + width, sizeof(value) - width) == 0);
}

static void
check_bad_reads(attribute_reader read, void *object, void *other, int attr,
    size_t width)
{
	enum { NEGATIVE_ATTRIBUTE = -1 };
	size_t written = SIZE_MAX;
	unsigned char value[sizeof(uint64_t) + 1] = { 0 };
	const unsigned char untouched[sizeof(value)] = { 0 };

	CHECK(read(NULL, attr, value, width, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(other, attr, value, width, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(object, NEGATIVE_ATTRIBUTE, value, width, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(object, UNKNOWN_ATTRIBUTE, value, width, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(object, attr, NULL, 0, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(object, attr, NULL, width, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(object, attr, value, width - 1, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(read(object, attr, value, width + 1, &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(written == SIZE_MAX);
	CHECK(memcmp(value, untouched, sizeof(value)) == 0);
}

struct layout_case {
	cublasLtMatrixLayoutAttribute_t attr;
	const void *initial;
	const void *updated;
	size_t width;
};

#define LAYOUT_CASE(attr_value, type, before, after) { \
	.attr = attr_value, .initial = &(type){ before }, \
	.updated = &(type){ after }, .width = sizeof(type) \
}

enum {
	ROWS = 3, UPDATED_ROWS = 5, COLS = 7, UPDATED_COLS = 9,
	LEADING_DIMENSION = 12, UPDATED_LEADING_DIMENSION = 16,
	SINGLE_MATRIX = 1, BATCHED_MATRICES = 4, STRIDED_BATCH_OFFSET = 144,
	COMPLEX_PLANE_OFFSET = 720
};

static void
check_layout_reads(cublasLtMatrixLayout_t layout)
{
	const struct layout_case cases[] = {
		LAYOUT_CASE(CUBLASLT_MATRIX_LAYOUT_TYPE, int32_t, CUDA_R_32F,
		    CUDA_C_32F),
		LAYOUT_CASE(CUBLASLT_MATRIX_LAYOUT_ORDER, int32_t, CUBLASLT_ORDER_COL,
		    CUBLASLT_ORDER_ROW),
		LAYOUT_CASE(CUBLASLT_MATRIX_LAYOUT_ROWS, uint64_t, ROWS, UPDATED_ROWS),
		LAYOUT_CASE(CUBLASLT_MATRIX_LAYOUT_COLS, uint64_t, COLS, UPDATED_COLS),
		LAYOUT_CASE(CUBLASLT_MATRIX_LAYOUT_LD, int64_t, LEADING_DIMENSION,
		    UPDATED_LEADING_DIMENSION),
		LAYOUT_CASE(CUBLASLT_MATRIX_LAYOUT_BATCH_COUNT, int32_t, SINGLE_MATRIX,
		    BATCHED_MATRICES),
		LAYOUT_CASE(CUBLASLT_MATRIX_LAYOUT_STRIDED_BATCH_OFFSET, int64_t, 0,
		    STRIDED_BATCH_OFFSET),
		LAYOUT_CASE(CUBLASLT_MATRIX_LAYOUT_PLANE_OFFSET, int64_t, 0,
		    COMPLEX_PLANE_OFFSET)
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct layout_case *entry = &cases[i];

		check_read(read_layout, layout, entry->attr, entry->initial,
		    entry->width);
		CHECK(cublasLtMatrixLayoutSetAttribute(layout, entry->attr,
		    entry->updated, entry->width) == CUBLAS_STATUS_SUCCESS);
		check_read(read_layout, layout, entry->attr, entry->updated,
		    entry->width);
	}
}

static void
check_object_getters(void)
{
	cublasLtMatrixLayout_t layout;
	cublasLtMatmulPreference_t pref;
	const uint32_t mode = CUBLASLT_SEARCH_BEST_FIT;
	const uint64_t default_workspace = 0, workspace = WORKSPACE_LIMIT;
	CHECK(cublasLtMatrixLayoutCreate(&layout, CUDA_R_32F, ROWS, COLS,
	    LEADING_DIMENSION) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulPreferenceCreate(&pref) == CUBLAS_STATUS_SUCCESS);
	check_layout_reads(layout);
	check_read(read_preference, pref, CUBLASLT_MATMUL_PREF_SEARCH_MODE,
	    &mode, sizeof(mode));
	check_read(read_preference, pref, CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES,
	    &default_workspace, sizeof(default_workspace));
	CHECK(cublasLtMatmulPreferenceSetAttribute(pref,
	    CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES, &workspace,
	    sizeof(workspace)) == CUBLAS_STATUS_SUCCESS);
	check_read(read_preference, pref, CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES,
	    &workspace, sizeof(workspace));
	check_bad_reads(read_layout, layout, pref, CUBLASLT_MATRIX_LAYOUT_ROWS,
	    sizeof(uint64_t));
	check_bad_reads(read_preference, pref, layout,
	    CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES, sizeof(workspace));
	CHECK(cublasLtMatmulPreferenceDestroy(pref) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutDestroy(layout) == CUBLAS_STATUS_SUCCESS);
}

int
main(void)
{
	check_pref();
	check_desc();
	check_object_getters();
	return (EXIT_SUCCESS);
}
