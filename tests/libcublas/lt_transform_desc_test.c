/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>

#include "lt_matmul_fixture.h"

enum { UNKNOWN_ATTRIBUTE = INT_MAX, NEGATIVE_ATTRIBUTE = -1 };

struct attribute_case {
	cublasLtMatrixTransformDescAttributes_t attr;
	int32_t initial, update;
};

static void
check_attribute(cublasLtMatrixTransformDesc_t desc,
    const struct attribute_case *entry)
{
	int32_t value = INT32_MIN;
	size_t written = SIZE_MAX;

	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, entry->attr, NULL,
	    0, &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(written == sizeof(value));
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, entry->attr, &value,
	    0, &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(value == INT32_MIN && written == sizeof(value));
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, entry->attr, &value,
	    sizeof(value), &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(value == entry->initial && written == sizeof(value));
	CHECK(cublasLtMatrixTransformDescSetAttribute(desc, entry->attr,
	    &entry->update, sizeof(entry->update)) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, entry->attr, &value,
	    sizeof(value), NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(value == entry->update);
}

static void
check_bad_reads(cublasLtMatrixTransformDesc_t desc,
    cublasLtMatrixTransformDesc_t wrong_object)
{
	const cublasLtMatrixTransformDescAttributes_t attr =
	    CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA;
	int32_t value = INT32_MIN;
	int64_t wide = INT64_MIN;
	size_t written = SIZE_MAX;

	CHECK(cublasLtMatrixTransformDescGetAttribute(NULL, attr, &value,
	    sizeof(value), &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescGetAttribute(wrong_object, attr, &value,
	    sizeof(value), &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, NEGATIVE_ATTRIBUTE,
	    &value, sizeof(value), &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, UNKNOWN_ATTRIBUTE,
	    &value, sizeof(value), &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, attr, NULL, 0, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, attr, NULL,
	    sizeof(value), &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, attr, &value,
	    sizeof(int16_t), &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, attr, &wide,
	    sizeof(wide), &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(value == INT32_MIN && wide == INT64_MIN && written == SIZE_MAX);
}

static void
check_bad_writes(cublasLtMatrixTransformDesc_t desc,
    cublasLtMatrixTransformDesc_t wrong_object)
{
	const cublasLtMatrixTransformDescAttributes_t attr =
	    CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA;
	const int32_t update = CUBLAS_OP_N;
	const int64_t wide = update;
	int32_t stored = INT32_MIN;

	const struct {
		cublasLtMatrixTransformDesc_t descriptor;
		cublasLtMatrixTransformDescAttributes_t attribute;
		const void *value;
		size_t width;
	} invalid[] = {
		{ NULL, attr, &update, sizeof(update) },
		{ wrong_object, attr, &update, sizeof(update) },
		{ desc, NEGATIVE_ATTRIBUTE, &update, sizeof(update) },
		{ desc, UNKNOWN_ATTRIBUTE, &update, sizeof(update) },
		{ desc, attr, NULL, sizeof(update) },
		{ desc, attr, &update, 0 },
		{ desc, attr, &wide, sizeof(wide) }
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
		CHECK(cublasLtMatrixTransformDescSetAttribute(invalid[i].descriptor,
		    invalid[i].attribute, invalid[i].value, invalid[i].width) ==
		    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescGetAttribute(desc, attr, &stored,
	    sizeof(stored), NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(stored == CUBLAS_OP_T);
}

int
main(void)
{
	const struct attribute_case cases[] = {
		{ .attr = CUBLASLT_MATRIX_TRANSFORM_DESC_SCALE_TYPE,
		  .initial = CUDA_R_32F, .update = CUDA_R_64F },
		{ .attr = CUBLASLT_MATRIX_TRANSFORM_DESC_POINTER_MODE,
		  .initial = CUBLASLT_POINTER_MODE_HOST, .update = CUBLASLT_POINTER_MODE_DEVICE },
		{ .attr = CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA,
		  .initial = CUBLAS_OP_N, .update = CUBLAS_OP_T },
		{ .attr = CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSB,
		  .initial = CUBLAS_OP_N, .update = CUBLAS_OP_C },
	};
	cublasLtMatrixTransformDesc_t desc;
	cublasLtMatmulDesc_t matmul;

	CHECK(cublasLtMatrixTransformDescCreate(NULL, CUDA_R_32F) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescCreate(&desc, CUDA_R_32F) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescCreate(&matmul, CUBLAS_COMPUTE_32F, CUDA_R_32F) ==
	    CUBLAS_STATUS_SUCCESS);
	const cublasLtMatrixTransformDesc_t wrong = (cublasLtMatrixTransformDesc_t)matmul;

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
		check_attribute(desc, &cases[i]);
	check_bad_reads(desc, wrong);
	check_bad_writes(desc, wrong);
	CHECK(cublasLtMatrixTransformDescDestroy(NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixTransformDescDestroy(wrong) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulDescDestroy(matmul) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixTransformDescDestroy(desc) == CUBLAS_STATUS_SUCCESS);
	return (EXIT_SUCCESS);
}
