/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <stdbool.h>
#include <string.h>

#include "lt_transform_fixture.h"

enum {
	ROWS = 2, COLS = 3, A_LD = 4, B_LD = 3, C_LD = 3,
	ONE_ROW = 1, ONE_COLUMN = 1, BATCHES = 2, BATCH_PITCH = 3,
	UNSUPPORTED_ORDER = INT32_MAX, INVALID_OPERATION = INT32_MAX,
	PLANAR_OFFSET = 16
};
static const float padding = -99.0f, zero = 0.0f, one = 1.0f;

static void
check_invalid_calls(const struct transform_call *call)
{
	struct transform_call bad = *call;
	float unchanged[COLS * C_LD];

	memcpy(unchanged, call->c, sizeof(unchanged));
	bad.handle = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_NOT_INITIALIZED);
	bad = *call;
	bad.desc = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.alpha = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.beta = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.ad = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad.a = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.b = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.c = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.cd = NULL;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.c = (void *)call->a;
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(memcmp(unchanged, call->c, sizeof(unchanged)) == 0);
}

static void
check_invalid_layouts(const struct transform_call *call)
{
	const int32_t order = UNSUPPORTED_ORDER, native_order = CUBLASLT_ORDER_COL;
	const int64_t plane = PLANAR_OFFSET, interleaved = 0;
	struct transform_call bad = *call;
	float unchanged[COLS * C_LD];

	memcpy(unchanged, call->c, sizeof(unchanged));
	bad.cd = transform_layout(CUDA_R_32F, ROWS, COLS, ROWS - 1,
	    CUBLASLT_ORDER_COL);
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixLayoutDestroy(bad.cd) == CUBLAS_STATUS_SUCCESS);
	bad.cd = transform_layout(CUDA_R_32F, ROWS, COLS + 1, C_LD,
	    CUBLASLT_ORDER_COL);
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixLayoutDestroy(bad.cd) == CUBLAS_STATUS_SUCCESS);
	bad.cd = transform_layout(CUDA_R_32F, ROWS, COLS, INT64_MAX,
	    CUBLASLT_ORDER_COL);
	CHECK(transform(&bad) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixLayoutDestroy(bad.cd) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutSetAttribute(call->cd, CUBLASLT_MATRIX_LAYOUT_ORDER,
	    &order, sizeof(order)) == CUBLAS_STATUS_SUCCESS);
	CHECK(transform(call) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasLtMatrixLayoutSetAttribute(call->cd, CUBLASLT_MATRIX_LAYOUT_ORDER,
	    &native_order, sizeof(native_order)) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutSetAttribute(call->cd, CUBLASLT_MATRIX_LAYOUT_PLANE_OFFSET,
	    &plane, sizeof(plane)) == CUBLAS_STATUS_SUCCESS);
	CHECK(transform(call) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasLtMatrixLayoutSetAttribute(call->cd, CUBLASLT_MATRIX_LAYOUT_PLANE_OFFSET,
	    &interleaved, sizeof(interleaved)) == CUBLAS_STATUS_SUCCESS);
	bad.cd = transform_layout(CUDA_R_8I, ROWS, COLS, C_LD, CUBLASLT_ORDER_COL);
	CHECK(transform(&bad) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasLtMatrixLayoutDestroy(bad.cd) == CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(unchanged, call->c, sizeof(unchanged)) == 0);
}

static void
check_invalid_settings(const struct transform_call *call)
{
	float unchanged[COLS * C_LD];

	memcpy(unchanged, call->c, sizeof(unchanged));
	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_POINTER_MODE,
	    CUBLASLT_POINTER_MODE_DEVICE_VECTOR);
	CHECK(transform(call) == CUBLAS_STATUS_NOT_SUPPORTED);
	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_POINTER_MODE,
	    CUBLASLT_POINTER_MODE_DEVICE);
	CHECK(transform(call) == CUBLAS_STATUS_NOT_SUPPORTED);
	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_POINTER_MODE,
	    CUBLASLT_POINTER_MODE_HOST);
	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA,
	    INVALID_OPERATION);
	CHECK(transform(call) == CUBLAS_STATUS_INVALID_VALUE);
	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA,
	    CUBLAS_OP_CONJG);
	CHECK(transform(call) == CUBLAS_STATUS_INVALID_VALUE);
	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA, CUBLAS_OP_N);
	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_SCALE_TYPE, CUDA_R_8I);
	CHECK(transform(call) == CUBLAS_STATUS_NOT_SUPPORTED);
	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_SCALE_TYPE, CUDA_R_32F);
	CHECK(memcmp(unchanged, call->c, sizeof(unchanged)) == 0);
}

static void
check_rectangular(bool unavailable)
{
	const float alpha = 2.0f, beta = -1.0f;
	const float a[ROWS * A_LD] = { 1, 2, 3, padding, 4, 5, 6, padding };
	const float b[COLS * B_LD] = { 10, 40, padding, 20, 50, padding, 30, 60, padding };
	const float expected[COLS * C_LD] = {
		-8, -32, padding, -16, -40, padding, -24, -48, padding
	};
	float c[COLS * C_LD];
	struct transform_call call = {
		.alpha = &alpha, .a = a, .beta = &beta, .b = b, .c = c
	};

	for (size_t i = 0; i < sizeof(c) / sizeof(c[0]); i++)
		c[i] = padding;
	transform_open(&call, CUDA_R_32F);
	call.ad = transform_layout(CUDA_R_32F, ROWS, COLS, A_LD, CUBLASLT_ORDER_ROW);
	call.bd = transform_layout(CUDA_R_32F, COLS, ROWS, B_LD, CUBLASLT_ORDER_ROW);
	call.cd = transform_layout(CUDA_R_32F, ROWS, COLS, C_LD, CUBLASLT_ORDER_COL);
	transform_attribute(call.desc, CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSB, CUBLAS_OP_T);
	if (unavailable) {
		CHECK(transform(&call) == CUBLAS_STATUS_NOT_SUPPORTED);
	} else {
		check_invalid_calls(&call);
		check_invalid_layouts(&call);
		check_invalid_settings(&call);
		CHECK(transform(&call) == CUBLAS_STATUS_SUCCESS);
		CHECK(memcmp(c, expected, sizeof(c)) == 0);
	}
	transform_close(&call);
}

static void
set_batch(cublasLtMatrixLayout_t layout, int32_t count, int64_t stride)
{
	CHECK(cublasLtMatrixLayoutSetAttribute(layout, CUBLASLT_MATRIX_LAYOUT_BATCH_COUNT,
	    &count, sizeof(count)) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutSetAttribute(layout,
	    CUBLASLT_MATRIX_LAYOUT_STRIDED_BATCH_OFFSET, &stride, sizeof(stride)) ==
	    CUBLAS_STATUS_SUCCESS);
}

static void
check_strided_batch(void)
{
	const double zero64 = 0.0, one64 = 1.0, pad64 = -43.0;
	const double exact64 = 1.0 + 0x1p-40;
	const double a[BATCHES * BATCH_PITCH] = { exact64, 2.0, pad64, 3.0, 4.0, pad64 };
	double c[BATCHES * BATCH_PITCH] = { pad64, pad64, pad64, pad64, pad64, pad64 };
	struct transform_call call = { .alpha = &one64, .a = a, .beta = &zero64, .c = c };

	transform_open(&call, CUDA_R_64F);
	call.ad = transform_layout(CUDA_R_64F, ONE_ROW, ROWS, ROWS, CUBLASLT_ORDER_ROW);
	call.cd = transform_layout(CUDA_R_64F, ONE_ROW, ROWS, ONE_ROW, CUBLASLT_ORDER_COL);
	set_batch(call.ad, BATCHES, BATCH_PITCH);
	set_batch(call.cd, BATCHES, 1);
	CHECK(transform(&call) == CUBLAS_STATUS_INVALID_VALUE);
	set_batch(call.cd, BATCHES, BATCH_PITCH);
	CHECK(transform(&call) == CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(a, c, sizeof(c)) == 0);
	transform_close(&call);
}

static void
check_complex_conjugation(void)
{
	const cuDoubleComplex alpha = { .x = 2.0, .y = 1.0 };
	const cuDoubleComplex beta = { 0 };
	const cuDoubleComplex a[ROWS] = { { .x = 3.0, .y = 4.0 }, { .x = 5.0, .y = 6.0 } };
	cuDoubleComplex c[ROWS] = { 0 };
	struct transform_call call = { .alpha = &alpha, .a = a, .beta = &beta, .c = c };

	transform_open(&call, CUDA_C_64F);
	call.ad = transform_layout(CUDA_C_64F, ONE_ROW, ROWS, ROWS, CUBLASLT_ORDER_ROW);
	call.cd = transform_layout(CUDA_C_64F, ROWS, ONE_COLUMN, ROWS, CUBLASLT_ORDER_COL);
	transform_attribute(call.desc, CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA, CUBLAS_OP_C);
	CHECK(transform(&call) == CUBLAS_STATUS_SUCCESS);
	CHECK(c[0].x == 10.0 && c[0].y == -5.0);
	CHECK(c[1].x == 16.0 && c[1].y == -7.0);
	transform_close(&call);
}

static void
check_narrow_conversion(void)
{
	enum { HALF_ONE = 0x3c00, HALF_TWO = 0x4000, BF16_ONE = 0x3f80, BF16_TWO = 0x4000 };
	const uint16_t a[ROWS] = { HALF_ONE, HALF_TWO };
	uint16_t c[ROWS] = { 0 };
	struct transform_call call = { .alpha = &one, .a = a, .beta = &zero, .c = c };

	transform_open(&call, CUDA_R_32F);
	call.ad = transform_layout(CUDA_R_16F, ROWS, ONE_COLUMN, ROWS, CUBLASLT_ORDER_COL);
	call.cd = transform_layout(CUDA_R_16BF, ROWS, ONE_COLUMN, ROWS, CUBLASLT_ORDER_COL);
	CHECK(transform(&call) == CUBLAS_STATUS_SUCCESS);
	CHECK(c[0] == BF16_ONE && c[1] == BF16_TWO);
	transform_close(&call);
}

static void
check_optional_inputs(void)
{
	const float multiplier = 2.0f, initial = 3.0f, expected = 6.0f;
	float c = initial;
	struct transform_call call = {
		.alpha = &zero, .beta = &multiplier, .b = &c, .c = &c
	};

	transform_open(&call, CUDA_R_32F);
	call.bd = transform_layout(CUDA_R_32F, ONE_ROW, ONE_COLUMN, ONE_ROW,
	    CUBLASLT_ORDER_COL);
	call.cd = transform_layout(CUDA_R_32F, ONE_ROW, ONE_COLUMN, ONE_ROW,
	    CUBLASLT_ORDER_COL);
	CHECK(transform(&call) == CUBLAS_STATUS_SUCCESS);
	CHECK(c == expected);

	struct transform_call both_absent = call;

	both_absent.beta = &zero;
	both_absent.b = NULL;
	both_absent.bd = NULL;
	CHECK(transform(&both_absent) == CUBLAS_STATUS_SUCCESS);
	CHECK(c == zero);
	transform_close(&call);
}

int
main(int argc, char *argv[])
{
	const bool unavailable = argc > 1 && strcmp(argv[1], "unavailable") == 0;

	check_rectangular(unavailable);
	if (!unavailable) {
		check_strided_batch();
		check_complex_conjugation();
		check_narrow_conversion();
		check_optional_inputs();
	}
	return (EXIT_SUCCESS);
}
