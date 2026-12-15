/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The cuBLASLt descriptors ggml builds for its FP8 path: the matmul
 * descriptor, the matrix layout and the preference.  An object keeps what a
 * program sets on it; the sizes of the attributes are checked, so a call
 * with the wrong size is refused instead of read as another type.  The
 * leading dimension of a layout is not negative, but is not checked against its rows: the order
 * attribute, set after the layout is made, says which of rows and columns
 * it has to hold, and the matmul (refused for now) is where that is judged.
 */
#include <stdlib.h>
#include <string.h>

#include "cublaslt_internal.h"

/* The size in bytes of each matmul descriptor attribute, by attribute
 * number; zero is an attribute the library does not have. */
static const unsigned char desc_sizes[CBLT_DESC_SLOTS] = {
	4, 4, 4, 4, 4, 4, 4, 4, 8, 0, 0, 0, 0, 0, 0, 0, 0, 8, 8, 8, 8, 8
};

/* The same for the matrix layout attributes. */
static const unsigned char layout_sizes[CBLT_LAYOUT_SLOTS] = {
	4, 4, 8, 8, 8, 4, 8, 8
};

/* Keep the bytes of an attribute: 0 when the attribute is unknown or the
 * value is missing or of another size. */
static int
attr_store(unsigned char (*slots)[CBLT_ATTR_BYTES], const unsigned char *sizes,
    int count, int attr, const void *buf, size_t size)
{
	if (buf == NULL || attr < 0 || attr >= count || sizes[attr] == 0 ||
	    size != sizes[attr])
		return (0);
	memcpy(slots[attr], buf, size);
	return (1);
}

static cublasStatus_t
attr_status(int stored)
{
	return (stored ? CUBLAS_STATUS_SUCCESS : CUBLAS_STATUS_INVALID_VALUE);
}

/* A new zero-filled object of the size, its mark written first: every
 * object of the library starts with its mark. */
static cublasStatus_t
object_new(void **out, size_t size, uint32_t magic)
{
	*out = calloc(1, size);
	if (*out == NULL)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	memcpy(*out, &magic, sizeof(magic));
	return (CUBLAS_STATUS_SUCCESS);
}

/* Whether the pointer is a live object of the kind the mark names. */
static int
object_live(const void *object, uint32_t magic)
{
	uint32_t seen = 0;

	if (object == NULL)
		return (0);
	memcpy(&seen, object, sizeof(seen));
	return (seen == magic);
}

static cublasStatus_t
object_free(void *object, uint32_t magic)
{
	uint32_t dead = 0;

	if (!object_live(object, magic))
		return (CUBLAS_STATUS_INVALID_VALUE);
	memcpy(object, &dead, sizeof(dead));
	free(object);
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasLtMatmulDescCreate(cublasLtMatmulDesc_t *matmulDesc,
    cublasComputeType_t computeType, cudaDataType_t scaleType)
{
	cublasStatus_t st;

	if (matmulDesc == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	st = object_new((void **)matmulDesc, sizeof(**matmulDesc),
	    CBLT_DESC_MAGIC);
	if (st == CUBLAS_STATUS_SUCCESS) {
		(*matmulDesc)->compute = (int)computeType;
		(*matmulDesc)->scale = (int)scaleType;
	}
	return (st);
}

cublasStatus_t
cublasLtMatmulDescDestroy(cublasLtMatmulDesc_t matmulDesc)
{
	return (object_free(matmulDesc, CBLT_DESC_MAGIC));
}

cublasStatus_t
cublasLtMatmulDescSetAttribute(cublasLtMatmulDesc_t matmulDesc,
    cublasLtMatmulDescAttributes_t attr, const void *buf, size_t sizeInBytes)
{
	if (!object_live(matmulDesc, CBLT_DESC_MAGIC))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (attr_status(attr_store(matmulDesc->attr, desc_sizes,
	    CBLT_DESC_SLOTS, (int)attr, buf, sizeInBytes)));
}

cublasStatus_t
cublasLtMatrixLayoutCreate(cublasLtMatrixLayout_t *matLayout, cudaDataType type,
    uint64_t rows, uint64_t cols, int64_t ld)
{
	cublasStatus_t st;

	if (matLayout == NULL || ld < 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	st = object_new((void **)matLayout, sizeof(**matLayout),
	    CBLT_LAYOUT_MAGIC);
	if (st == CUBLAS_STATUS_SUCCESS) {
		(*matLayout)->type = (int)type;
		(*matLayout)->rows = rows;
		(*matLayout)->cols = cols;
		(*matLayout)->ld = ld;
	}
	return (st);
}

cublasStatus_t
cublasLtMatrixLayoutDestroy(cublasLtMatrixLayout_t matLayout)
{
	return (object_free(matLayout, CBLT_LAYOUT_MAGIC));
}

cublasStatus_t
cublasLtMatrixLayoutSetAttribute(cublasLtMatrixLayout_t matLayout,
    cublasLtMatrixLayoutAttribute_t attr, const void *buf, size_t sizeInBytes)
{
	if (!object_live(matLayout, CBLT_LAYOUT_MAGIC))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (attr_status(attr_store(matLayout->attr, layout_sizes,
	    CBLT_LAYOUT_SLOTS, (int)attr, buf, sizeInBytes)));
}

cublasStatus_t
cublasLtMatmulPreferenceCreate(cublasLtMatmulPreference_t *pref)
{
	if (pref == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (object_new((void **)pref, sizeof(**pref), CBLT_PREF_MAGIC));
}

cublasStatus_t
cublasLtMatmulPreferenceDestroy(cublasLtMatmulPreference_t pref)
{
	return (object_free(pref, CBLT_PREF_MAGIC));
}
