/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <limits.h>
#include <stdbool.h>
#include <string.h>

#include "lt_matmul_fixture.h"

enum {
	ALGORITHM_CAPACITY = 2, UNKNOWN_ID = INT_MAX, UNWRITTEN_ID = -1,
	FIXTURE_WIDTH = 1, WRONG_WIDTH = 2,
	E4M3_ONE = 0x38, E4M3_TWO = 0x40, FP8_PRODUCT = 2,
	FP4_LD = 32, FP4_OUTPUT_LD = 4, FP4_SCALE_ALIGNMENT = 16
};

struct algo_signature {
	cublasComputeType_t compute;
	cudaDataType_t scale, a, b, c, d;
};

static cublasStatus_t
get_ids(cublasLtHandle_t handle, struct algo_signature type, int requested,
    int *ids, int *count)
{
	return (cublasLtMatmulAlgoGetIds(handle, type.compute, type.scale,
	    type.a, type.b, type.c, type.d, requested, ids, count));
}

static cublasStatus_t
init_algo(cublasLtHandle_t handle, struct algo_signature type, int id,
    cublasLtMatmulAlgo_t *algo)
{
	return (cublasLtMatmulAlgoInit(handle, type.compute, type.scale,
	    type.a, type.b, type.c, type.d, id, algo));
}

static cublasStatus_t
check_algo(const struct lt_fixture *f, const struct lt_call *call,
    const cublasLtMatmulAlgo_t *algo, cublasLtMatmulHeuristicResult_t *result)
{
	return (cublasLtMatmulAlgoCheck(f->handle, f->desc, f->ad, f->bd,
	    call->cd, call->dd, algo, result));
}

static struct algo_signature
signature(cudaDataType_t input, cudaDataType_t output)
{
	return ((struct algo_signature){
	    .compute = CUBLAS_COMPUTE_32F, .scale = CUDA_R_32F,
	    .a = input, .b = input, .c = output, .d = output
	});
}

static int
supported_id(cublasLtHandle_t handle, struct algo_signature type)
{
	int ids[ALGORITHM_CAPACITY] = { UNWRITTEN_ID, UNWRITTEN_ID };
	int count;

	CHECK(get_ids(handle, type, ALGORITHM_CAPACITY, ids, &count) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(count == 1);
	CHECK(ids[0] != UNWRITTEN_ID);
	CHECK(ids[1] == UNWRITTEN_ID);
	return (ids[0]);
}

static void
check_discovery(cublasLtHandle_t handle, struct algo_signature type, int id)
{
	const cublasLtMatmulAlgo_t pristine = { 0 };
	cublasLtMatmulAlgo_t algo = pristine;
	int count, returned = UNWRITTEN_ID;

	CHECK(get_ids(NULL, type, 1, &returned, &count) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(get_ids(handle, type, 0, &returned, &count) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(get_ids(handle, type, -1, &returned, &count) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(get_ids(handle, type, 1, NULL, &count) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(get_ids(handle, type, 1, &returned, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(returned == UNWRITTEN_ID);
	CHECK(get_ids(handle, type, 1, &returned, &count) == CUBLAS_STATUS_SUCCESS);
	CHECK(count == 1 && returned == id);

	CHECK(init_algo(NULL, type, id, &algo) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(init_algo(handle, type, id, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(init_algo(handle, type, UNKNOWN_ID, &algo) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(init_algo(handle, type, UNWRITTEN_ID, &algo) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(memcmp(&pristine, &algo, sizeof(algo)) == 0);
}

static void
check_unsupported_types(cublasLtHandle_t handle, struct algo_signature type,
    int id)
{
	const cublasLtMatmulAlgo_t pristine = { 0 };
	cublasLtMatmulAlgo_t algo = pristine;
	int returned = UNWRITTEN_ID;
	int count = UNWRITTEN_ID;

	CHECK(get_ids(handle, type, 1, &returned, &count) == CUBLAS_STATUS_SUCCESS);
	CHECK(count == 0 && returned == UNWRITTEN_ID);
	CHECK(init_algo(handle, type, id, &algo) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(memcmp(&pristine, &algo, sizeof(algo)) == 0);
}

static void
check_tuples(cublasLtHandle_t handle)
{
	const struct algo_signature fp8 = signature(CUDA_R_8F_E4M3, CUDA_R_32F);
	const struct algo_signature fp4 = signature(CUDA_R_4F_E2M1, CUDA_R_32F);
	const int fp8_id = supported_id(handle, fp8);
	const int fp4_id = supported_id(handle, fp4);
	cublasLtMatmulAlgo_t algo;
	struct algo_signature bad = fp8;

	CHECK(fp8_id != fp4_id);
	CHECK(supported_id(handle, signature(fp8.a, CUDA_R_16BF)) == fp8_id);
	CHECK(supported_id(handle, signature(fp4.a, CUDA_R_16BF)) == fp4_id);
	CHECK(supported_id(handle, signature(fp4.a, CUDA_R_16F)) == fp4_id);
	check_discovery(handle, fp8, fp8_id);
	CHECK(init_algo(handle, fp4, fp8_id, &algo) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(init_algo(handle, fp8, fp4_id, &algo) == CUBLAS_STATUS_NOT_SUPPORTED);
	bad.b = fp4.b;
	check_unsupported_types(handle, bad, fp8_id);
	bad = fp8;
	bad.c = CUDA_R_16BF;
	check_unsupported_types(handle, bad, fp8_id);
	bad = signature(fp8.a, CUDA_R_16F);
	check_unsupported_types(handle, bad, fp8_id);
	bad = fp8;
	bad.compute = CUBLAS_COMPUTE_64F;
	check_unsupported_types(handle, bad, fp8_id);
	bad = fp8;
	bad.scale = CUDA_R_64F;
	check_unsupported_types(handle, bad, fp8_id);
}

static void
check_invalid(const struct lt_fixture *f, const struct lt_call *call,
    const cublasLtMatmulAlgo_t *algo)
{
	const cublasLtMatmulAlgo_t invalid = { 0 };
	const int32_t no_transpose = CUBLAS_OP_N, transpose = CUBLAS_OP_T;
	cublasLtMatmulHeuristicResult_t result = {
	    .workspaceSize = SIZE_MAX, .state = CUBLAS_STATUS_INTERNAL_ERROR,
	    .wavesCount = -1.0f
	};
	struct lt_fixture bad = *f;
	struct lt_call bad_call = *call;

	bad.handle = NULL;
	CHECK(check_algo(&bad, call, algo, &result) == CUBLAS_STATUS_NOT_INITIALIZED);
	bad = *f;
	bad.desc = NULL;
	CHECK(check_algo(&bad, call, algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	bad_call.dd = NULL;
	CHECK(check_algo(f, &bad_call, algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(check_algo(f, call, NULL, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(check_algo(f, call, algo, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(check_algo(f, call, &invalid, &result) == CUBLAS_STATUS_INVALID_VALUE);

	CHECK(cublasLtMatrixLayoutCreate(&bad_call.dd, CUDA_R_32F, WRONG_WIDTH,
	    FIXTURE_WIDTH, WRONG_WIDTH) == CUBLAS_STATUS_SUCCESS);
	CHECK(check_algo(f, &bad_call, algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatrixLayoutDestroy(bad_call.dd) == CUBLAS_STATUS_SUCCESS);

	CHECK(cublasLtMatmulDescSetAttribute(f->desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    &no_transpose, sizeof(no_transpose)) == CUBLAS_STATUS_SUCCESS);
	CHECK(check_algo(f, call, algo, &result) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasLtMatmulDescSetAttribute(f->desc, CUBLASLT_MATMUL_DESC_TRANSA,
	    &transpose, sizeof(transpose)) == CUBLAS_STATUS_SUCCESS);
	CHECK(result.workspaceSize == SIZE_MAX);
	CHECK(result.state == CUBLAS_STATUS_INTERNAL_ERROR);
	CHECK(result.wavesCount == -1.0f);
}

static void
check_bound_output(const struct lt_fixture *f, const struct lt_call *call,
    int id)
{
	const struct algo_signature bf16 = signature(CUDA_R_8F_E4M3, CUDA_R_16BF);
	const struct algo_signature fp32 = signature(CUDA_R_8F_E4M3, CUDA_R_32F);
	const int32_t wrong_scale_type = CUDA_R_64F, scale_type = CUDA_R_32F;
	cublasLtMatmulHeuristicResult_t result;
	cublasLtMatmulAlgo_t algo;

	CHECK(init_algo(f->handle, bf16, id, &algo) == CUBLAS_STATUS_SUCCESS);
	CHECK(check_algo(f, call, &algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	struct lt_call bad = *call;

	bad.algo = &algo;
	CHECK(lt_fixture_matmul(f, &bad) == CUBLAS_STATUS_INVALID_VALUE);

	CHECK(init_algo(f->handle, fp32, id, &algo) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescSetAttribute(f->desc, CUBLASLT_MATMUL_DESC_SCALE_TYPE,
	    &wrong_scale_type, sizeof(wrong_scale_type)) == CUBLAS_STATUS_SUCCESS);
	CHECK(check_algo(f, call, &algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasLtMatmulDescSetAttribute(f->desc, CUBLASLT_MATMUL_DESC_SCALE_TYPE,
	    &scale_type, sizeof(scale_type)) == CUBLAS_STATUS_SUCCESS);
}

static void
check_fp8(bool device_unavailable)
{
	const struct algo_signature fp8 = signature(CUDA_R_8F_E4M3, CUDA_R_32F);
	const uint8_t a = E4M3_ONE, b = E4M3_TWO;
	const float alpha = 1.0f, beta = 0.0f;
	float c = 0.0f, d = 0.0f;
	struct lt_fixture f = { .a = &a, .b = &b };
	struct lt_call call = { .alpha = &alpha, .beta = &beta, .c = &c, .d = &d };
	cublasLtMatmulHeuristicResult_t result, heuristic;
	cublasLtMatmulAlgo_t algo;
	int found, id;

	fp8_fixture_init(&f, FIXTURE_WIDTH, NULL, NULL, NULL);
	CHECK(cublasLtMatrixLayoutCreate(&call.cd, CUDA_R_32F, FIXTURE_WIDTH,
	    FIXTURE_WIDTH, FIXTURE_WIDTH) == CUBLAS_STATUS_SUCCESS);
	call.dd = call.cd;
	id = supported_id(f.handle, fp8);
	CHECK(init_algo(f.handle, fp8, id, &algo) == CUBLAS_STATUS_SUCCESS);
	if (device_unavailable) {
		CHECK(check_algo(&f, &call, &algo, &result) ==
		    CUBLAS_STATUS_NOT_SUPPORTED);
	} else {
		check_tuples(f.handle);
		check_invalid(&f, &call, &algo);
		check_bound_output(&f, &call, id);
		result = (cublasLtMatmulHeuristicResult_t){ .algo = algo };
		CHECK(check_algo(&f, &call, &result.algo, &result) ==
		    CUBLAS_STATUS_SUCCESS);
		CHECK(memcmp(&algo, &result.algo, sizeof(algo)) == 0);
		CHECK(result.state == CUBLAS_STATUS_SUCCESS);
		CHECK(result.workspaceSize == 0 && result.wavesCount == 0.0f);
		CHECK(lt_fixture_heuristic(&f, &call, 1, &heuristic, &found) ==
		    CUBLAS_STATUS_SUCCESS);
		CHECK(found == 1 && memcmp(&algo, &heuristic.algo, sizeof(algo)) == 0);
		call.algo = &result.algo;
		CHECK(lt_fixture_matmul(&f, &call) == CUBLAS_STATUS_SUCCESS);
		CHECK(d == FP8_PRODUCT);
	}
	CHECK(cublasLtMatrixLayoutDestroy(call.cd) == CUBLAS_STATUS_SUCCESS);
	lt_fixture_destroy(&f);
}

static void
check_fp4(void)
{
	const int32_t block_scale = CUBLASLT_MATMUL_MATRIX_SCALE_VEC16_UE4M3;
	const int32_t scalar_scale = CUBLASLT_MATMUL_MATRIX_SCALE_SCALAR_32F;
	_Alignas(FP4_SCALE_ALIGNMENT) const uint8_t scales = E4M3_ONE;
	const struct algo_signature fp4 = signature(CUDA_R_4F_E2M1, CUDA_R_32F);
	struct lt_fixture f;
	struct lt_call call = { 0 };
	cublasLtMatmulAlgo_t algo;
	cublasLtMatmulHeuristicResult_t result;
	int id;

	lt_fixture_init(&f, &scales, &scales, NULL);
	CHECK(cublasLtMatrixLayoutCreate(&f.ad, fp4.a, FIXTURE_WIDTH, FIXTURE_WIDTH,
	    FP4_LD) == CUBLAS_STATUS_SUCCESS);
	f.bd = f.ad;
	CHECK(cublasLtMatrixLayoutCreate(&call.cd, fp4.c, FIXTURE_WIDTH,
	    FIXTURE_WIDTH, FP4_OUTPUT_LD) == CUBLAS_STATUS_SUCCESS);
	call.dd = call.cd;
	id = supported_id(f.handle, fp4);
	CHECK(init_algo(f.handle, fp4, id, &algo) == CUBLAS_STATUS_SUCCESS);
	CHECK(check_algo(&f, &call, &algo, &result) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasLtMatmulDescSetAttribute(f.desc, CUBLASLT_MATMUL_DESC_A_SCALE_MODE,
	    &block_scale, sizeof(block_scale)) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescSetAttribute(f.desc, CUBLASLT_MATMUL_DESC_B_SCALE_MODE,
	    &block_scale, sizeof(block_scale)) == CUBLAS_STATUS_SUCCESS);
	CHECK(check_algo(&f, &call, &algo, &result) == CUBLAS_STATUS_SUCCESS);
	CHECK(result.state == CUBLAS_STATUS_SUCCESS && result.workspaceSize == 0);
	CHECK(cublasLtMatmulDescSetAttribute(f.desc, CUBLASLT_MATMUL_DESC_B_SCALE_MODE,
	    &scalar_scale, sizeof(scalar_scale)) == CUBLAS_STATUS_SUCCESS);
	CHECK(check_algo(&f, &call, &algo, &result) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasLtMatrixLayoutDestroy(call.cd) == CUBLAS_STATUS_SUCCESS);
	lt_fixture_destroy(&f);
}

int
main(int argc, char **argv)
{
	const bool unavailable = argc > 1 && strcmp(argv[1], "unavailable") == 0;

	check_fp8(unavailable);
	if (!unavailable)
		check_fp4();
	return (EXIT_SUCCESS);
}
