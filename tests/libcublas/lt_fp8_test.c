/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "lt_matmul_fixture.h"

enum {
	TILE_WIDTH = 16,
	OPERAND_ALIGNMENT = 16,
	FLOAT_LD = 20,
	BFLOAT_LD = 24,
	REQUESTED_ALGORITHMS = 1
};

enum {
	E4M3_SMALLEST_SUBNORMAL = 0x01,
	E4M3_ONE = 0x38,
	E4M3_NEGATIVE_ONE = 0xb8,
	E4M3_TWO = 0x40,
	BFLOAT_THREE = 0x4040,
	BFLOAT_FIFTY_NINE = 0x426c,
	BFLOAT_SIXTY_THREE = 0x427c,
	BFLOAT_SIXTY_SEVEN = 0x4286,
	BFLOAT_SEVENTY_ONE = 0x428e
};

static void
test_invalid_calls(struct lt_fixture f, const struct lt_call *valid)
{
	const cublasLtMatmulAlgo_t unknown_algo = { 0 };
	struct lt_call call;
	struct lt_fixture fixture;

	fixture = f;
	fixture.handle = NULL;
	CHECK(lt_fixture_matmul(&fixture, valid) == CUBLAS_STATUS_NOT_INITIALIZED);
	fixture = f;
	fixture.a = NULL;
	CHECK(lt_fixture_matmul(&fixture, valid) == CUBLAS_STATUS_INVALID_VALUE);
	fixture = f;
	fixture.b = NULL;
	CHECK(lt_fixture_matmul(&fixture, valid) == CUBLAS_STATUS_INVALID_VALUE);
	call = *valid;
	call.alpha = NULL;
	CHECK(lt_fixture_matmul(&f, &call) == CUBLAS_STATUS_INVALID_VALUE);
	call = *valid;
	call.beta = NULL;
	CHECK(lt_fixture_matmul(&f, &call) == CUBLAS_STATUS_INVALID_VALUE);
	call = *valid;
	call.c = NULL;
	CHECK(lt_fixture_matmul(&f, &call) == CUBLAS_STATUS_INVALID_VALUE);
	call = *valid;
	call.d = NULL;
	CHECK(lt_fixture_matmul(&f, &call) == CUBLAS_STATUS_INVALID_VALUE);
	call = *valid;
	call.algo = &unknown_algo;
	CHECK(lt_fixture_matmul(&f, &call) == CUBLAS_STATUS_INVALID_VALUE);
	call = *valid;
	call.workspace_size = sizeof(float);
	CHECK(lt_fixture_matmul(&f, &call) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
test_layout_diagnostics(const struct lt_fixture *f, const struct lt_call *call,
    cudaDataType dtype, int ld)
{
	const struct {
		uint64_t cols;
		int64_t ld;
		int32_t order;
		cublasStatus_t status;
	} cases[] = {
		{ .cols = TILE_WIDTH - 1, .ld = ld, .order = CUBLASLT_ORDER_COL,
		  .status = CUBLAS_STATUS_INVALID_VALUE },
		{ .cols = TILE_WIDTH, .ld = TILE_WIDTH - 1,
		  .order = CUBLASLT_ORDER_COL, .status = CUBLAS_STATUS_INVALID_VALUE },
		{ .cols = TILE_WIDTH, .ld = INT64_MAX, .order = CUBLASLT_ORDER_COL,
		  .status = CUBLAS_STATUS_INVALID_VALUE },
		{ .cols = TILE_WIDTH, .ld = ld, .order = CUBLASLT_ORDER_ROW,
		  .status = CUBLAS_STATUS_NOT_SUPPORTED }
	};
	struct lt_call bad = *call;
	cublasLtMatmulHeuristicResult_t rejected;
	int found;

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		CHECK(cublasLtMatrixLayoutCreate(&bad.dd, dtype, TILE_WIDTH,
		    cases[i].cols, cases[i].ld) == CUBLAS_STATUS_SUCCESS);
		CHECK(cublasLtMatrixLayoutSetAttribute(bad.dd,
		    CUBLASLT_MATRIX_LAYOUT_ORDER, &cases[i].order,
		    sizeof(cases[i].order)) == CUBLAS_STATUS_SUCCESS);
		CHECK(lt_fixture_heuristic(f, &bad, REQUESTED_ALGORITHMS, &rejected,
		    &found) == cases[i].status);
		CHECK(found == 0);
		CHECK(cublasLtMatrixLayoutDestroy(bad.dd) == CUBLAS_STATUS_SUCCESS);
	}
}

static void
test_heuristic(const struct lt_fixture *f, const struct lt_call *call)
{
	struct lt_fixture invalid = *f;
	cublasLtMatmulHeuristicResult_t rejected;
	int found = -1;

	invalid.handle = NULL;
	CHECK(lt_fixture_heuristic(&invalid, call, REQUESTED_ALGORITHMS, &rejected,
	    &found) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(lt_fixture_heuristic(f, call, 0, &rejected, &found) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(lt_fixture_heuristic(f, call, REQUESTED_ALGORITHMS, NULL, &found) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	invalid = *f;
	invalid.pref = NULL;
	CHECK(lt_fixture_heuristic(&invalid, call, REQUESTED_ALGORITHMS, &rejected,
	    &found) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(found == 0);
	invalid = *f;
	invalid.bd = NULL;
	CHECK(lt_fixture_heuristic(&invalid, call, REQUESTED_ALGORITHMS, &rejected,
	    &found) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(found == 0);
	invalid = *f;
	invalid.desc = NULL;
	CHECK(lt_fixture_heuristic(&invalid, call, REQUESTED_ALGORITHMS, &rejected,
	    &found) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(found == 0);
}

static void
run_case(const struct lt_fixture *f, cudaDataType dtype, int ld,
    const void *c, void *d, bool unavailable)
{
	cublasLtMatmulHeuristicResult_t result;
	const float alpha = 0.5f, beta = 2.0f;
	struct lt_call call = { .alpha = &alpha, .beta = &beta, .c = c, .d = d };
	const cublasStatus_t expected = unavailable ?
	    CUBLAS_STATUS_NOT_SUPPORTED : CUBLAS_STATUS_SUCCESS;
	int found = -1;

	CHECK(cublasLtMatrixLayoutCreate(&call.cd, dtype, TILE_WIDTH,
	    TILE_WIDTH, ld) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutCreate(&call.dd, dtype, TILE_WIDTH,
	    TILE_WIDTH, ld) == CUBLAS_STATUS_SUCCESS);
	CHECK(lt_fixture_heuristic(f, &call, REQUESTED_ALGORITHMS, &result, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(lt_fixture_heuristic(f, &call, REQUESTED_ALGORITHMS, &result, &found) ==
	    expected);
	if (unavailable) {
		CHECK(found == 0);
	} else {
		CHECK(found == REQUESTED_ALGORITHMS);
		CHECK(result.workspaceSize == 0);
		CHECK(result.state == CUBLAS_STATUS_SUCCESS);
		test_heuristic(f, &call);
		test_layout_diagnostics(f, &call, dtype, ld);
		call.algo = &result.algo;
		test_invalid_calls(*f, &call);
		CHECK(lt_fixture_matmul(f, &call) == CUBLAS_STATUS_SUCCESS);
		call.algo = NULL;
	}
	CHECK(lt_fixture_matmul(f, &call) == expected);
	CHECK(cublasLtMatrixLayoutDestroy(call.dd) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutDestroy(call.cd) == CUBLAS_STATUS_SUCCESS);
}

int
main(int argc, char **argv)
{
	const bool unavailable = argc > 1 && strcmp(argv[1], "unavailable") == 0;
	const float base = 3.0f, ordinary_cell = 67.0f, changed_cell = 71.0f;
	const int changed_row = 1, negative_row = 2, subnormal_row = 3;
	const float negative_cell = 59.0f, subnormal_cell = 63.0078125f;
	float expected_float[TILE_WIDTH];
	uint16_t expected_bfloat[TILE_WIDTH];
	const float scale_a = 2.0f, scale_b = 2.0f, scale_c = 0.5f;
	_Alignas(OPERAND_ALIGNMENT) uint8_t a[TILE_WIDTH * TILE_WIDTH];
	_Alignas(OPERAND_ALIGNMENT) uint8_t b[TILE_WIDTH * TILE_WIDTH];
	_Alignas(OPERAND_ALIGNMENT) float cf[FLOAT_LD * TILE_WIDTH];
	_Alignas(OPERAND_ALIGNMENT) float df[FLOAT_LD * TILE_WIDTH] = { 0 };
	_Alignas(OPERAND_ALIGNMENT) uint16_t cb[BFLOAT_LD * TILE_WIDTH];
	_Alignas(OPERAND_ALIGNMENT) uint16_t db[BFLOAT_LD * TILE_WIDTH] = { 0 };

	for (size_t i = 0; i < sizeof(a); i++) {
		a[i] = E4M3_ONE;
		b[i] = E4M3_TWO;
	}
	a[changed_row * TILE_WIDTH] = E4M3_TWO;
	a[negative_row * TILE_WIDTH] = E4M3_NEGATIVE_ONE;
	a[subnormal_row * TILE_WIDTH] = E4M3_SMALLEST_SUBNORMAL;
	for (int row = 0; row < TILE_WIDTH; row++) {
		expected_float[row] = ordinary_cell;
		expected_bfloat[row] = BFLOAT_SIXTY_SEVEN;
	}
	expected_float[changed_row] = changed_cell;
	expected_bfloat[changed_row] = BFLOAT_SEVENTY_ONE;
	expected_float[negative_row] = negative_cell;
	expected_bfloat[negative_row] = BFLOAT_FIFTY_NINE;
	expected_float[subnormal_row] = subnormal_cell;
	expected_bfloat[subnormal_row] = BFLOAT_SIXTY_THREE;
	for (size_t i = 0; i < sizeof(cf) / sizeof(cf[0]); i++)
		cf[i] = base;
	for (size_t i = 0; i < sizeof(cb) / sizeof(cb[0]); i++)
		cb[i] = BFLOAT_THREE;

	struct lt_fixture f = { .a = a, .b = b };

	fp8_fixture_init(&f, TILE_WIDTH, &scale_a, &scale_b, &scale_c);
	run_case(&f, CUDA_R_32F, FLOAT_LD, cf, df, unavailable);
	run_case(&f, CUDA_R_16BF, BFLOAT_LD, cb, db, unavailable);
	for (int col = 0; col < TILE_WIDTH; col++) {
		for (int row = 0; row < TILE_WIDTH; row++) {
			CHECK(df[col * FLOAT_LD + row] ==
			    (unavailable ? 0.0f : expected_float[row]));
			CHECK(db[col * BFLOAT_LD + row] ==
			    (unavailable ? 0 : expected_bfloat[row]));
		}
		CHECK(df[col * FLOAT_LD + TILE_WIDTH] == 0.0f);
		CHECK(db[col * BFLOAT_LD + TILE_WIDTH] == 0);
	}

	lt_fixture_destroy(&f);
	return (EXIT_SUCCESS);
}
