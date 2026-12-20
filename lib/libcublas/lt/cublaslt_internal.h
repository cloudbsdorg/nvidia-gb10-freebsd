/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cublaslt_internal.h - what the files of libcublasLt share.
 */
#ifndef CUBLASLT_INTERNAL_H_
#define CUBLASLT_INTERNAL_H_

#include <stdbool.h>
#include <stdint.h>

#include <cublasLt.h>

/* The mark of a live handle; see CB_HANDLE_MAGIC in libcublas. */
#define CBLT_HANDLE_MAGIC 0x43424c54u

struct cublasLtContext {
	uint32_t magic;
};

enum cblt_backend { CBLT_UNAVAILABLE, CBLT_HOST, CBLT_DEVICE };

enum cblt_backend cblt_backend_select(void);
int cblt_handle_valid(cublasLtHandle_t h);
bool cblt_object_live(const void *object, uint32_t magic);
cublasStatus_t cblt_attr_load(const void *value, size_t width, void *buf,
    size_t size, size_t *written);

/* The marks of the live descriptors, layouts and preferences. */
#define CBLT_DESC_MAGIC 0x43424c44u
#define CBLT_LAYOUT_MAGIC 0x43424c4cu
#define CBLT_PREF_MAGIC 0x43424c50u
#define CBLT_TRANSFORM_MAGIC 0x43424c58u

/* An attribute is kept as its bytes: a slot is as wide as the widest
 * attribute (a pointer or a 64-bit integer), and there is one slot per
 * attribute number of the reference up to the last one the library knows. */
#define CBLT_ATTR_BYTES 8
#define CBLT_DESC_SLOTS (CUBLASLT_MATMUL_DESC_B_SCALE_MODE + 1)
#define CBLT_LAYOUT_SLOTS (CUBLASLT_MATRIX_LAYOUT_PLANE_OFFSET + 1)
#define CBLT_PREF_SLOTS (CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES + 1)
#define CBLT_TRANSFORM_SLOTS (CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSB + 1)

struct cublasLtMatmulDescOpaque {
	uint32_t magic;
	unsigned char attr[CBLT_DESC_SLOTS][CBLT_ATTR_BYTES];
};

struct cublasLtMatrixTransformDescOpaque {
	uint32_t magic;
	unsigned char attr[CBLT_TRANSFORM_SLOTS][CBLT_ATTR_BYTES];
};

struct cblt_matrix_info {
	uint64_t rows, cols;
	int64_t ld, stride, plane;
	int32_t type, order, batch;
};

struct cublasLtMatrixLayoutOpaque {
	uint32_t magic;
	struct cblt_matrix_info info;
};

struct cublasLtMatmulPreferenceOpaque {
	uint32_t magic;
	unsigned char attr[CBLT_PREF_SLOTS][CBLT_ATTR_BYTES];
};

#endif /* CUBLASLT_INTERNAL_H_ */
