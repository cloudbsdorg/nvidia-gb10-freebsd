/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#ifdef TEST_FP4_DEVICE
#include <cuda_runtime_api.h>
#endif

#include "lt_matmul_fixture.h"

enum {
	ALIGNMENT = 16,
	ROWS = 144,
	COLS = 8,
	INNER = 96,
	OUT_LD = ROWS + 8,
	ELEMENTS_PER_BYTE = 2,
	IN_BYTES_PER_COL = INNER / ELEMENTS_PER_BYTE,
	SCALES_PER_TILE = 512,
	INNER_TILES = 2,
	A_SCALE_BYTES = SCALES_PER_TILE * INNER_TILES * 2,
	B_SCALE_BYTES = SCALES_PER_TILE * INNER_TILES,

	E2M1_PAIR_OF_ONES = 0x22,
	E2M1_FIRST_ONE_SECOND_TWO = 0x42,
	E2M1_FIRST_TWO_SECOND_ONE = 0x24,
	E2M1_FIRST_NEGATIVE_ONE = 0x2a,
	UE4M3_ONE = 0x38,
	UE4M3_ONE_IGNORED_SIGN = 0xb8,
	UE4M3_TWO = 0x40,
	UE4M3_THREE = 0x44,

	FIRST_ROW = 0,
	NEXT_ROW = 1,
	NEXT_ROW_GROUP = 32,
	NEXT_OUTER_TILE = 128,
	FIRST_COLUMN = 0,
	NEXT_COLUMN = 1,
	THIRD_COLUMN = 2,
	A_FIRST_ROW_FIRST_BLOCK = 0,
	A_FIRST_ROW_SECOND_BLOCK = 1,
	A_NEXT_GROUP_FIRST_BLOCK = 4,
	A_NEXT_ROW_NEXT_TILE = SCALES_PER_TILE + 16,
	A_NEXT_OUTER_FIRST_BLOCK = SCALES_PER_TILE * INNER_TILES,
	B_FIRST_COLUMN_FIRST_BLOCK = 0,
	B_FIRST_COLUMN_SECOND_BLOCK = 1,
	B_NEXT_COLUMN_FIRST_BLOCK = 16,
	B_FIRST_COLUMN_NEXT_TILE = SCALES_PER_TILE,
	B_THIRD_COLUMN_NEXT_TILE = SCALES_PER_TILE + 32
};

enum answer {
	ANSWER_ZERO_PRODUCT,
	ANSWER_PRODUCT_13,
	ANSWER_PRODUCT_50,
	ANSWER_PRODUCT_28,
	ANSWER_PRODUCT_34,
	ANSWER_PRODUCT_48,
	ANSWER_PRODUCT_64,
	ANSWER_PRODUCT_96
};

static const enum answer answers[COLS][ROWS] = {
	[FIRST_COLUMN] = {
		[FIRST_ROW] = ANSWER_PRODUCT_50,
		[NEXT_ROW] = ANSWER_PRODUCT_96,
		[NEXT_ROW_GROUP] = ANSWER_PRODUCT_34,
		[NEXT_OUTER_TILE] = ANSWER_PRODUCT_13
	},
	[NEXT_COLUMN] = {
		[FIRST_ROW] = ANSWER_PRODUCT_34,
		[NEXT_ROW_GROUP] = ANSWER_PRODUCT_64,
		[NEXT_OUTER_TILE] = ANSWER_PRODUCT_28
	},
	[THIRD_COLUMN] = { [NEXT_ROW] = ANSWER_PRODUCT_48 }
};

struct expected_cell {
	float f32;
	uint16_t half, bfloat;
};

/* Independent exact FP32/BF16/FP16 encodings of dot * 0.5 + 2 * 1.5. */
static const struct expected_cell expected[] = {
	[ANSWER_ZERO_PRODUCT] = { .f32 = 3.0f, .half = 0x4200, .bfloat = 0x4040 },
	[ANSWER_PRODUCT_13] = { .f32 = 9.5f, .half = 0x48c0, .bfloat = 0x4118 },
	[ANSWER_PRODUCT_50] = { .f32 = 28.0f, .half = 0x4f00, .bfloat = 0x41e0 },
	[ANSWER_PRODUCT_28] = { .f32 = 17.0f, .half = 0x4c40, .bfloat = 0x4188 },
	[ANSWER_PRODUCT_34] = { .f32 = 20.0f, .half = 0x4d00, .bfloat = 0x41a0 },
	[ANSWER_PRODUCT_48] = { .f32 = 27.0f, .half = 0x4ec0, .bfloat = 0x41d8 },
	[ANSWER_PRODUCT_64] = { .f32 = 35.0f, .half = 0x5060, .bfloat = 0x420c },
	[ANSWER_PRODUCT_96] = { .f32 = 51.0f, .half = 0x5260, .bfloat = 0x424c }
};

static void *
upload(void *host, size_t bytes, cudaStream_t stream)
{
#ifdef TEST_FP4_DEVICE
	void *device;

	CHECK(cudaMalloc(&device, bytes) == cudaSuccess);
	CHECK(cudaMemcpyAsync(device, host, bytes, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return (device);
#else
	(void)bytes;
	(void)stream;
	return (host);
#endif
}

static void
finish(void *host, void *device, size_t bytes, cudaStream_t stream, bool read)
{
#ifdef TEST_FP4_DEVICE
	if (read)
		CHECK(cudaMemcpyAsync(host, device, bytes, cudaMemcpyDeviceToHost,
		    stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
	CHECK(cudaFree(device) == cudaSuccess);
#else
	(void)host;
	(void)device;
	(void)bytes;
	(void)stream;
	(void)read;
#endif
}

static void
set_scale_pointer(cublasLtMatmulDesc_t desc, cublasLtMatmulDescAttributes_t attr,
    const void *value)
{
	CHECK(cublasLtMatmulDescSetAttribute(desc, attr, &value, sizeof(value)) ==
	    CUBLAS_STATUS_SUCCESS);
}

static void
set_scale_mode(cublasLtMatmulDesc_t desc, cublasLtMatmulDescAttributes_t attr,
    int32_t mode)
{
	int32_t actual;

	CHECK(cublasLtMatmulDescSetAttribute(desc, attr, &mode, sizeof(mode)) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute(desc, attr, &actual, sizeof(actual),
	    NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(actual == mode);
}

static void
check_rejected(const struct lt_fixture *f, const struct lt_call *call,
    void *a_scale, void *b_scale)
{
	const int32_t block = CUBLASLT_MATMUL_MATRIX_SCALE_VEC16_UE4M3;
	const int32_t scalar = CUBLASLT_MATMUL_MATRIX_SCALE_SCALAR_32F;
	cublasLtMatmulHeuristicResult_t result;
	int found;

	set_scale_pointer(f->desc, CUBLASLT_MATMUL_DESC_B_SCALE_POINTER, NULL);
	CHECK(lt_fixture_heuristic(f, call, 1, &result, &found) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(found == 0);
	set_scale_pointer(f->desc, CUBLASLT_MATMUL_DESC_B_SCALE_POINTER, b_scale);

	set_scale_mode(f->desc, CUBLASLT_MATMUL_DESC_B_SCALE_MODE, scalar);
	CHECK(lt_fixture_heuristic(f, call, 1, &result, &found) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(found == 0);
	set_scale_mode(f->desc, CUBLASLT_MATMUL_DESC_B_SCALE_MODE, block);

	set_scale_pointer(f->desc, CUBLASLT_MATMUL_DESC_A_SCALE_POINTER,
	    (const uint8_t *)a_scale + 1);
	CHECK(lt_fixture_heuristic(f, call, 1, &result, &found) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(found == 0);
	set_scale_pointer(f->desc, CUBLASLT_MATMUL_DESC_A_SCALE_POINTER, a_scale);

	set_scale_pointer(f->desc, CUBLASLT_MATMUL_DESC_C_SCALE_POINTER, a_scale);
	CHECK(lt_fixture_heuristic(f, call, 1, &result, &found) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(found == 0);
	set_scale_pointer(f->desc, CUBLASLT_MATMUL_DESC_C_SCALE_POINTER, NULL);
}

static void
run_case(const struct lt_fixture *f, cudaStream_t stream, bool fake,
    cudaDataType_t type, void *a_scale, void *b_scale)
{
	enum { BFLOAT_ONE_AND_HALF = 0x3fc0, HALF_ONE_AND_HALF = 0x3e00 };
	const float alpha = 0.5f, beta = 2.0f;
	_Alignas(ALIGNMENT) float cf[COLS][OUT_LD], df[COLS][OUT_LD] = { 0 };
	_Alignas(ALIGNMENT) uint16_t cs[COLS][OUT_LD], ds[COLS][OUT_LD] = { 0 };
	const bool wide = type == CUDA_R_32F;
	const bool half = type == CUDA_R_16F;
	const uint16_t c16 = half ? HALF_ONE_AND_HALF : BFLOAT_ONE_AND_HALF;
	void *c = wide ? (void *)cf : cs;
	void *d = wide ? (void *)df : ds;
	const size_t bytes = wide ? sizeof(df) : sizeof(ds);
	cublasLtMatmulHeuristicResult_t result;
	struct lt_call call = { .alpha = &alpha, .beta = &beta, .stream = stream };
	struct lt_fixture bad = *f;
	int found;

	for (size_t col = 0; col < COLS; col++)
		for (size_t row = 0; row < OUT_LD; row++) {
			cf[col][row] = 1.5f;
			cs[col][row] = c16;
		}
	call.c = upload(c, bytes, stream);
	call.d = upload(d, bytes, stream);
	CHECK(cublasLtMatrixLayoutCreate(&call.cd, type, ROWS, COLS,
	    OUT_LD) == CUBLAS_STATUS_SUCCESS);
	call.dd = call.cd;
	check_rejected(f, &call, a_scale, b_scale);
	CHECK(cublasLtMatrixLayoutCreate(&bad.ad, CUDA_R_4F_E2M1, INNER, ROWS,
	    INNER + ELEMENTS_PER_BYTE) == CUBLAS_STATUS_SUCCESS);
	CHECK(lt_fixture_heuristic(&bad, &call, 1, &result, &found) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(found == 0);
	CHECK(cublasLtMatrixLayoutDestroy(bad.ad) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutCreate(&bad.ad, CUDA_R_8F_E4M3, INNER, ROWS,
	    INNER) == CUBLAS_STATUS_SUCCESS);
	CHECK(lt_fixture_heuristic(&bad, &call, 1, &result, &found) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(found == 0);
	CHECK(cublasLtMatrixLayoutDestroy(bad.ad) == CUBLAS_STATUS_SUCCESS);
	bad.ad = f->ad;
	CHECK(lt_fixture_heuristic(f, &call, 1, &result, &found) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(found == 1);
	CHECK(result.workspaceSize == 0);
	call.algo = &result.algo;
	bad.a = (const uint8_t *)f->a + 1;
	CHECK(lt_fixture_matmul(&bad, &call) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(lt_fixture_matmul(f, &call) == CUBLAS_STATUS_SUCCESS);
	finish(d, call.d, bytes, stream, true);
	finish(c, (void *)call.c, bytes, stream, false);
	for (size_t col = 0; col < COLS; col++)
		for (size_t row = 0; row < OUT_LD; row++) {
			struct expected_cell want = { 0 };

			if (!fake && row < ROWS)
				want = expected[answers[col][row]];
			if (wide)
				CHECK(df[col][row] == want.f32);
			else
				CHECK(ds[col][row] == (half ? want.half : want.bfloat));
		}
	CHECK(cublasLtMatrixLayoutDestroy(call.cd) == CUBLAS_STATUS_SUCCESS);
}

int
main(int argc, char **argv)
{
	_Alignas(ALIGNMENT) uint8_t a[ROWS * IN_BYTES_PER_COL];
	_Alignas(ALIGNMENT) uint8_t b[COLS * IN_BYTES_PER_COL];
	_Alignas(ALIGNMENT) uint8_t a_scale[A_SCALE_BYTES] = {
		[A_FIRST_ROW_FIRST_BLOCK] = UE4M3_ONE,
		[A_FIRST_ROW_SECOND_BLOCK] = UE4M3_TWO,
		[A_NEXT_GROUP_FIRST_BLOCK] = UE4M3_TWO,
		[A_NEXT_ROW_NEXT_TILE] = UE4M3_THREE,
		[A_NEXT_OUTER_FIRST_BLOCK] = UE4M3_ONE_IGNORED_SIGN
	};
	_Alignas(ALIGNMENT) uint8_t b_scale[B_SCALE_BYTES] = {
		[B_FIRST_COLUMN_FIRST_BLOCK] = UE4M3_ONE,
		[B_FIRST_COLUMN_SECOND_BLOCK] = UE4M3_ONE,
		[B_NEXT_COLUMN_FIRST_BLOCK] = UE4M3_TWO,
		[B_FIRST_COLUMN_NEXT_TILE] = UE4M3_TWO,
		[B_THIRD_COLUMN_NEXT_TILE] = UE4M3_ONE
	};
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const int32_t block = CUBLASLT_MATMUL_MATRIX_SCALE_VEC16_UE4M3;
	cudaStream_t stream = NULL;
	struct lt_fixture f = { 0 };

#ifdef TEST_FP4_DEVICE
	CHECK(cudaStreamCreate(&stream) == cudaSuccess);
#endif
	memset(a, E2M1_PAIR_OF_ONES, sizeof(a));
	memset(b, E2M1_PAIR_OF_ONES, sizeof(b));
	a[0] = E2M1_FIRST_ONE_SECOND_TWO;
	b[0] = E2M1_FIRST_TWO_SECOND_ONE;
	a[NEXT_OUTER_TILE * IN_BYTES_PER_COL] = E2M1_FIRST_NEGATIVE_ONE;
	f.a = upload(a, sizeof(a), stream);
	f.b = upload(b, sizeof(b), stream);
	void *as = upload(a_scale, sizeof(a_scale), stream);
	void *bs = upload(b_scale, sizeof(b_scale), stream);

	lt_fixture_init(&f, as, bs, NULL);
	CHECK(cublasLtMatrixLayoutCreate(&f.ad, CUDA_R_4F_E2M1, INNER, ROWS,
	    INNER) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutCreate(&f.bd, CUDA_R_4F_E2M1, INNER, COLS,
	    INNER) == CUBLAS_STATUS_SUCCESS);
	set_scale_mode(f.desc, CUBLASLT_MATMUL_DESC_A_SCALE_MODE, block);
	set_scale_mode(f.desc, CUBLASLT_MATMUL_DESC_B_SCALE_MODE, block);
	run_case(&f, stream, fake, CUDA_R_32F, as, bs);
	run_case(&f, stream, fake, CUDA_R_16BF, as, bs);
	run_case(&f, stream, fake, CUDA_R_16F, as, bs);
	lt_fixture_destroy(&f);
	finish(b_scale, bs, sizeof(b_scale), stream, false);
	finish(a_scale, as, sizeof(a_scale), stream, false);
	finish(b, (void *)f.b, sizeof(b), stream, false);
	finish(a, (void *)f.a, sizeof(a), stream, false);
#ifdef TEST_FP4_DEVICE
	CHECK(cudaStreamDestroy(stream) == cudaSuccess);
#endif
	return (EXIT_SUCCESS);
}
