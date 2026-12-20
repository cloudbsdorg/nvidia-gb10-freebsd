/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fake_cublas_lt.c - the cuBLASLt half of the fake library cublas-conf is
 * proven against: descriptors that check what they are given, a search that
 * finds no algorithm, a matmul that is refused.  Every object is a
 * zero-filled block; the checks are on the sizes of the attributes.
 */
#include <stdint.h>
#include <stdlib.h>

#include <cublasLt.h>
#include <cublas_v2.h>

#include "cb_gemm.h"
#include "cublas_api_args.h"

struct cublasLtContext { int live; };
struct cublasLtMatmulDescOpaque { int live; };
struct cublasLtMatrixLayoutOpaque { int live; };
struct cublasLtMatmulPreferenceOpaque { int live; };

/* A new object: a zero-filled block of one int. */
static cublasStatus_t
object_new(void **out, cublasStatus_t on_null)
{
	if (out == NULL)
		return (on_null);
	*out = calloc(1, sizeof(int));
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
object_free(void *object, cublasStatus_t on_null)
{
	if (object == NULL)
		return (on_null);
	free(object);
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasLtCreate(cublasLtHandle_t *h)
{
	return (object_new((void **)h, CUBLAS_STATUS_INVALID_VALUE));
}

cublasStatus_t
cublasLtDestroy(cublasLtHandle_t h)
{
	return (object_free(h, CUBLAS_STATUS_NOT_INITIALIZED));
}

cublasStatus_t
cublasLtMatmulDescCreate(cublasLtMatmulDesc_t *d, cublasComputeType_t c,
    cudaDataType_t s)
{
	(void)c;
	(void)s;
	return (object_new((void **)d, CUBLAS_STATUS_INVALID_VALUE));
}

cublasStatus_t
cublasLtMatmulDescDestroy(cublasLtMatmulDesc_t d)
{
	return (object_free(d, CUBLAS_STATUS_INVALID_VALUE));
}

cublasStatus_t
cublasLtMatrixLayoutDestroy(cublasLtMatrixLayout_t l)
{
	return (object_free(l, CUBLAS_STATUS_INVALID_VALUE));
}

cublasStatus_t
cublasLtMatmulPreferenceCreate(cublasLtMatmulPreference_t *p)
{
	return (object_new((void **)p, CUBLAS_STATUS_INVALID_VALUE));
}

cublasStatus_t
cublasLtMatmulPreferenceDestroy(cublasLtMatmulPreference_t p)
{
	return (object_free(p, CUBLAS_STATUS_INVALID_VALUE));
}

/* An attribute is accepted when its object and value exist and the size is
 * the size of the attribute's type; zero is an attribute the object does
 * not have. */
static cublasStatus_t
attribute_check(const void *object, const void *buf, size_t size, size_t want)
{
	if (object == NULL || buf == NULL || want == 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (size == want ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_INVALID_VALUE);
}

static size_t
desc_size(cublasLtMatmulDescAttributes_t a)
{
	if (a == CUBLASLT_MATMUL_DESC_TRANSA)
		return (sizeof(int));
	if (a == CUBLASLT_MATMUL_DESC_A_SCALE_POINTER ||
	    a == CUBLASLT_MATMUL_DESC_B_SCALE_POINTER)
		return (sizeof(void *));
	return (0);
}

static size_t
layout_size(cublasLtMatrixLayoutAttribute_t a)
{
	if (a == CUBLASLT_MATRIX_LAYOUT_BATCH_COUNT)
		return (sizeof(int32_t));
	if (a == CUBLASLT_MATRIX_LAYOUT_STRIDED_BATCH_OFFSET)
		return (sizeof(int64_t));
	return (0);
}

cublasStatus_t
cublasLtMatmulDescSetAttribute(cublasLtMatmulDesc_t d,
    cublasLtMatmulDescAttributes_t a, const void *buf, size_t size)
{
	return (attribute_check(d, buf, size, desc_size(a)));
}

cublasStatus_t
cublasLtMatrixLayoutSetAttribute(cublasLtMatrixLayout_t l,
    cublasLtMatrixLayoutAttribute_t a, const void *buf, size_t size)
{
	return (attribute_check(l, buf, size, layout_size(a)));
}

cublasStatus_t
cublasLtMatrixLayoutCreate(cublasLtMatrixLayout_t *l, cudaDataType t,
    uint64_t rows, uint64_t cols, int64_t ld)
{
	(void)t;
	(void)rows;
	(void)cols;
	if (ld < 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (object_new((void **)l, CUBLAS_STATUS_INVALID_VALUE));
}

cublasStatus_t
cb_impl_cublasLtMatmulAlgoGetIds(
    const struct cb_args_cublasLtMatmulAlgoGetIds *a)
{
	(void)a;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cb_impl_cublasLtMatmulAlgoInit(const struct cb_args_cublasLtMatmulAlgoInit *a)
{
	(void)a;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cb_impl_cublasLtMatmulAlgoGetHeuristic(
    const struct cb_args_cublasLtMatmulAlgoGetHeuristic *a)
{
	if (a->returnAlgoCount == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*a->returnAlgoCount = 0;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cb_impl_cublasLtMatmul(const struct cb_args_cublasLtMatmul *a)
{
	(void)a;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}

cublasStatus_t
cb_impl_cublasLtMatrixTransform(const struct cb_args_cublasLtMatrixTransform *args)
{
	(void)args;
	return (CUBLAS_STATUS_NOT_SUPPORTED);
}
