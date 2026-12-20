/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef TEST_LIBCUBLAS_LT_TRANSFORM_FIXTURE_H_
#define TEST_LIBCUBLAS_LT_TRANSFORM_FIXTURE_H_

#include "lt_matmul_fixture.h"

struct transform_call {
	cublasLtHandle_t handle;
	cublasLtMatrixTransformDesc_t desc;
	const void *alpha, *a, *beta, *b;
	void *c;
	cublasLtMatrixLayout_t ad, bd, cd;
	cudaStream_t stream;
};

static inline cublasStatus_t
transform(const struct transform_call *call)
{
	return (cublasLtMatrixTransform(call->handle, call->desc, call->alpha,
	    call->a, call->ad, call->beta, call->b, call->bd, call->c, call->cd,
	    call->stream));
}

static inline void
transform_attribute(cublasLtMatrixTransformDesc_t desc,
    cublasLtMatrixTransformDescAttributes_t attr, int32_t value)
{
	CHECK(cublasLtMatrixTransformDescSetAttribute(desc, attr, &value,
	    sizeof(value)) == CUBLAS_STATUS_SUCCESS);
}

static inline cublasLtMatrixLayout_t
transform_layout(cudaDataType_t type, uint64_t rows, uint64_t cols, int64_t ld,
    cublasLtOrder_t order)
{
	cublasLtMatrixLayout_t layout;
	const int32_t value = order;

	CHECK(cublasLtMatrixLayoutCreate(&layout, type, rows, cols, ld) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutSetAttribute(layout, CUBLASLT_MATRIX_LAYOUT_ORDER,
	    &value, sizeof(value)) == CUBLAS_STATUS_SUCCESS);
	return (layout);
}

static inline void
transform_open(struct transform_call *call, cudaDataType_t scale_type)
{
	CHECK(cublasLtCreate(&call->handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixTransformDescCreate(&call->desc, scale_type) ==
	    CUBLAS_STATUS_SUCCESS);
}

static inline void
transform_close(const struct transform_call *call)
{
	if (call->ad != NULL)
		CHECK(cublasLtMatrixLayoutDestroy(call->ad) == CUBLAS_STATUS_SUCCESS);
	if (call->bd != NULL)
		CHECK(cublasLtMatrixLayoutDestroy(call->bd) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutDestroy(call->cd) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixTransformDescDestroy(call->desc) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtDestroy(call->handle) == CUBLAS_STATUS_SUCCESS);
}

#endif
