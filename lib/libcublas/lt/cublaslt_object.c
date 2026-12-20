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
 * it has to hold. Matmul checks the leading dimension against that order.
 */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "cublaslt_internal.h"

/* The size in bytes of each matmul descriptor attribute, by attribute
 * number; zero is an attribute the library does not have. */
static const unsigned char desc_sizes[CBLT_DESC_SLOTS] = {
	[CUBLASLT_MATMUL_DESC_COMPUTE_TYPE] = sizeof(int32_t),
	[CUBLASLT_MATMUL_DESC_SCALE_TYPE] = sizeof(int32_t),
	[CUBLASLT_MATMUL_DESC_POINTER_MODE] = sizeof(int32_t),
	[CUBLASLT_MATMUL_DESC_TRANSA] = sizeof(int32_t),
	[CUBLASLT_MATMUL_DESC_TRANSB] = sizeof(int32_t),
	[CUBLASLT_MATMUL_DESC_TRANSC] = sizeof(int32_t),
	[CUBLASLT_MATMUL_DESC_FILL_MODE] = sizeof(int32_t),
	[CUBLASLT_MATMUL_DESC_EPILOGUE] = sizeof(uint32_t),
	[CUBLASLT_MATMUL_DESC_BIAS_POINTER] = sizeof(void *),
	[CUBLASLT_MATMUL_DESC_A_SCALE_POINTER] = sizeof(void *),
	[CUBLASLT_MATMUL_DESC_B_SCALE_POINTER] = sizeof(void *),
	[CUBLASLT_MATMUL_DESC_C_SCALE_POINTER] = sizeof(void *),
	[CUBLASLT_MATMUL_DESC_D_SCALE_POINTER] = sizeof(void *),
	[CUBLASLT_MATMUL_DESC_AMAX_D_POINTER] = sizeof(void *),
	[CUBLASLT_MATMUL_DESC_A_SCALE_MODE] = sizeof(int32_t),
	[CUBLASLT_MATMUL_DESC_B_SCALE_MODE] = sizeof(int32_t)
};

/* The sizes of the search preferences declared in the native SDK. */
static const unsigned char pref_sizes[CBLT_PREF_SLOTS] = {
	[CUBLASLT_MATMUL_PREF_SEARCH_MODE] = sizeof(uint32_t),
	[CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES] = sizeof(uint64_t)
};

static const unsigned char transform_sizes[CBLT_TRANSFORM_SLOTS] = {
	[CUBLASLT_MATRIX_TRANSFORM_DESC_SCALE_TYPE] = sizeof(int32_t),
	[CUBLASLT_MATRIX_TRANSFORM_DESC_POINTER_MODE] = sizeof(int32_t),
	[CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA] = sizeof(int32_t),
	[CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSB] = sizeof(int32_t)
};

struct object_attribute_table {
	uint32_t magic;
	size_t offset;
	int count;
	const unsigned char *sizes;
};

static const struct object_attribute_table desc_attributes = {
	.magic = CBLT_DESC_MAGIC,
	.offset = offsetof(struct cublasLtMatmulDescOpaque, attr),
	.count = CBLT_DESC_SLOTS,
	.sizes = desc_sizes,
};

static const struct object_attribute_table pref_attributes = {
	.magic = CBLT_PREF_MAGIC,
	.offset = offsetof(struct cublasLtMatmulPreferenceOpaque, attr),
	.count = CBLT_PREF_SLOTS,
	.sizes = pref_sizes,
};

static const struct object_attribute_table transform_attributes = {
	.magic = CBLT_TRANSFORM_MAGIC,
	.offset = offsetof(struct cublasLtMatrixTransformDescOpaque, attr),
	.count = CBLT_TRANSFORM_SLOTS,
	.sizes = transform_sizes,
};

/* Each public layout attribute selects one member of the typed layout. */
struct layout_attribute {
	size_t offset;
	size_t size;
};

#define LAYOUT_ATTRIBUTE(field) { \
	.offset = offsetof(struct cblt_matrix_info, field), \
	.size = sizeof(((struct cblt_matrix_info *)0)->field) \
}

static const struct layout_attribute layout_fields[CBLT_LAYOUT_SLOTS] = {
	[CUBLASLT_MATRIX_LAYOUT_TYPE] = LAYOUT_ATTRIBUTE(type),
	[CUBLASLT_MATRIX_LAYOUT_ORDER] = LAYOUT_ATTRIBUTE(order),
	[CUBLASLT_MATRIX_LAYOUT_ROWS] = LAYOUT_ATTRIBUTE(rows),
	[CUBLASLT_MATRIX_LAYOUT_COLS] = LAYOUT_ATTRIBUTE(cols),
	[CUBLASLT_MATRIX_LAYOUT_LD] = LAYOUT_ATTRIBUTE(ld),
	[CUBLASLT_MATRIX_LAYOUT_BATCH_COUNT] = LAYOUT_ATTRIBUTE(batch),
	[CUBLASLT_MATRIX_LAYOUT_STRIDED_BATCH_OFFSET] = LAYOUT_ATTRIBUTE(stride),
	[CUBLASLT_MATRIX_LAYOUT_PLANE_OFFSET] = LAYOUT_ATTRIBUTE(plane)
};

/* A zero-size request returns only the attribute's width. */
cublasStatus_t
cblt_attr_load(const void *value, size_t width, void *buf, size_t size,
    size_t *written)
{
	if (width == 0 || (size == 0 && written == NULL) ||
	    (size != 0 && (buf == NULL || size != width)))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (size != 0)
		memcpy(buf, value, width);
	if (written != NULL)
		*written = width;
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
object_attr_load(const void *object, const struct object_attribute_table *table,
    int index, void *buf, size_t size, size_t *written)
{
	const unsigned char *bytes = object;

	if (!cblt_object_live(object, table->magic) ||
	    index < 0 || index >= table->count)
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (cblt_attr_load(bytes + table->offset + index * CBLT_ATTR_BYTES,
	    table->sizes[index], buf, size, written));
}

static cublasStatus_t
object_attr_store(void *object, const struct object_attribute_table *table,
    int index, const void *buf, size_t size)
{
	unsigned char *bytes = object;

	if (!cblt_object_live(object, table->magic) || buf == NULL ||
	    index < 0 || index >= table->count || table->sizes[index] == 0 ||
	    size != table->sizes[index])
		return (CUBLAS_STATUS_INVALID_VALUE);
	memcpy(bytes + table->offset + index * CBLT_ATTR_BYTES, buf, size);
	return (CUBLAS_STATUS_SUCCESS);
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
bool
cblt_object_live(const void *object, uint32_t magic)
{
	uint32_t seen = 0;

	if (object == NULL)
		return (false);
	memcpy(&seen, object, sizeof(seen));
	return (seen == magic);
}

static cublasStatus_t
object_free(void *object, uint32_t magic)
{
	uint32_t dead = 0;

	if (!cblt_object_live(object, magic))
		return (CUBLAS_STATUS_INVALID_VALUE);
	memcpy(object, &dead, sizeof(dead));
	free(object);
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasLtMatmulDescCreate(cublasLtMatmulDesc_t *matmulDesc,
    cublasComputeType_t computeType, cudaDataType_t scaleType)
{
	const int32_t compute = computeType, scale = scaleType;
	const int32_t fill = CUBLAS_FILL_MODE_FULL;
	const uint32_t epilogue = CUBLASLT_EPILOGUE_DEFAULT;
	cublasStatus_t st;
	cublasLtMatmulDesc_t desc;

	if (matmulDesc == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	st = object_new((void **)matmulDesc, sizeof(**matmulDesc),
	    CBLT_DESC_MAGIC);
	if (st != CUBLAS_STATUS_SUCCESS)
		return (st);

	/* Zero initializes host pointer mode, no transpose, and null pointers. */
	desc = *matmulDesc;
	memcpy(desc->attr[CUBLASLT_MATMUL_DESC_COMPUTE_TYPE], &compute,
	    sizeof(compute));
	memcpy(desc->attr[CUBLASLT_MATMUL_DESC_SCALE_TYPE], &scale, sizeof(scale));
	memcpy(desc->attr[CUBLASLT_MATMUL_DESC_FILL_MODE], &fill, sizeof(fill));
	memcpy(desc->attr[CUBLASLT_MATMUL_DESC_EPILOGUE], &epilogue,
	    sizeof(epilogue));
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasLtMatmulDescDestroy(cublasLtMatmulDesc_t matmulDesc)
{
	return (object_free(matmulDesc, CBLT_DESC_MAGIC));
}

cublasStatus_t
cublasLtMatmulDescGetAttribute(cublasLtMatmulDesc_t matmulDesc,
    cublasLtMatmulDescAttributes_t attr, void *buf, size_t sizeInBytes,
    size_t *sizeWritten)
{
	return (object_attr_load(matmulDesc, &desc_attributes, (int)attr, buf,
	    sizeInBytes, sizeWritten));
}

cublasStatus_t
cublasLtMatmulPreferenceGetAttribute(cublasLtMatmulPreference_t pref,
    cublasLtMatmulPreferenceAttributes_t attr, void *buf, size_t sizeInBytes,
    size_t *sizeWritten)
{
	return (object_attr_load(pref, &pref_attributes, (int)attr, buf,
	    sizeInBytes, sizeWritten));
}

cublasStatus_t
cublasLtMatmulDescSetAttribute(cublasLtMatmulDesc_t matmulDesc,
    cublasLtMatmulDescAttributes_t attr, const void *buf, size_t sizeInBytes)
{
	return (object_attr_store(matmulDesc, &desc_attributes, (int)attr, buf,
	    sizeInBytes));
}

cublasStatus_t
cublasLtMatrixLayoutCreate(cublasLtMatrixLayout_t *matLayout, cudaDataType type,
    uint64_t rows, uint64_t cols, int64_t ld)
{
	cublasStatus_t status;

	if (matLayout == NULL || ld < 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	status = object_new((void **)matLayout, sizeof(**matLayout),
	    CBLT_LAYOUT_MAGIC);
	if (status == CUBLAS_STATUS_SUCCESS)
		(*matLayout)->info = (struct cblt_matrix_info){
		    .type = type, .order = CUBLASLT_ORDER_COL, .rows = rows,
		    .cols = cols, .ld = ld, .batch = 1
		};
	return (status);
}

cublasStatus_t
cublasLtMatrixLayoutDestroy(cublasLtMatrixLayout_t matLayout)
{
	return (object_free(matLayout, CBLT_LAYOUT_MAGIC));
}

cublasStatus_t
cublasLtMatrixLayoutGetAttribute(cublasLtMatrixLayout_t matLayout,
    cublasLtMatrixLayoutAttribute_t attr, void *buf, size_t sizeInBytes,
    size_t *sizeWritten)
{
	const int index = (int)attr;
	const struct layout_attribute *field;

	if (!cblt_object_live(matLayout, CBLT_LAYOUT_MAGIC) ||
	    index < 0 || index >= CBLT_LAYOUT_SLOTS)
		return (CUBLAS_STATUS_INVALID_VALUE);
	field = &layout_fields[index];
	return (cblt_attr_load((const unsigned char *)&matLayout->info +
	    field->offset, field->size, buf, sizeInBytes, sizeWritten));
}

cublasStatus_t
cublasLtMatrixLayoutSetAttribute(cublasLtMatrixLayout_t matLayout,
    cublasLtMatrixLayoutAttribute_t attr, const void *buf, size_t sizeInBytes)
{
	const int index = (int)attr;
	const struct layout_attribute *field;

	if (!cblt_object_live(matLayout, CBLT_LAYOUT_MAGIC) || buf == NULL ||
	    index < 0 || index >= CBLT_LAYOUT_SLOTS)
		return (CUBLAS_STATUS_INVALID_VALUE);
	field = &layout_fields[index];
	if (field->size == 0 || sizeInBytes != field->size)
		return (CUBLAS_STATUS_INVALID_VALUE);
	memcpy((unsigned char *)&matLayout->info + field->offset, buf,
	    field->size);
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasLtMatmulPreferenceCreate(cublasLtMatmulPreference_t *pref)
{
	if (pref == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (object_new((void **)pref, sizeof(**pref), CBLT_PREF_MAGIC));
}

cublasStatus_t
cublasLtMatmulPreferenceSetAttribute(cublasLtMatmulPreference_t pref,
    cublasLtMatmulPreferenceAttributes_t attr, const void *buf,
    size_t sizeInBytes)
{
	return (object_attr_store(pref, &pref_attributes, (int)attr, buf,
	    sizeInBytes));
}

cublasStatus_t
cublasLtMatmulPreferenceDestroy(cublasLtMatmulPreference_t pref)
{
	return (object_free(pref, CBLT_PREF_MAGIC));
}

cublasStatus_t
cublasLtMatrixTransformDescCreate(cublasLtMatrixTransformDesc_t *transformDesc,
    cudaDataType scaleType)
{
	const int32_t scale = scaleType;
	cublasStatus_t status;

	if (transformDesc == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	status = object_new((void **)transformDesc, sizeof(**transformDesc),
	    CBLT_TRANSFORM_MAGIC);
	/* Zero initializes host scalar mode and both non-transpose operations. */
	if (status == CUBLAS_STATUS_SUCCESS)
		memcpy((*transformDesc)->attr[CUBLASLT_MATRIX_TRANSFORM_DESC_SCALE_TYPE],
		    &scale, sizeof(scale));
	return (status);
}

cublasStatus_t
cublasLtMatrixTransformDescDestroy(cublasLtMatrixTransformDesc_t transformDesc)
{
	return (object_free(transformDesc, CBLT_TRANSFORM_MAGIC));
}

cublasStatus_t
cublasLtMatrixTransformDescGetAttribute(
    cublasLtMatrixTransformDesc_t transformDesc,
    cublasLtMatrixTransformDescAttributes_t attr, void *buf, size_t sizeInBytes,
    size_t *sizeWritten)
{
	return (object_attr_load(transformDesc, &transform_attributes, (int)attr,
	    buf, sizeInBytes, sizeWritten));
}

cublasStatus_t
cublasLtMatrixTransformDescSetAttribute(
    cublasLtMatrixTransformDesc_t transformDesc,
    cublasLtMatrixTransformDescAttributes_t attr, const void *buf,
    size_t sizeInBytes)
{
	return (object_attr_store(transformDesc, &transform_attributes, (int)attr,
	    buf, sizeInBytes));
}
