/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuBLASLt algorithm check and algorithm configuration queries, and the
 * pointer-mode names: the check answers for the native FP8 and FP4
 * algorithms and refuses every other algorithm or problem.  Run with
 * CUBLAS_NATIVE_BACKEND=host, or with "unavailable" on a library that has
 * no device kernels.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "lt_matmul_fixture.h"

enum {
	SIDE = 16,		/* rows and columns of D */
	FP4_INNER = 64,		/* K of the FP4 problem: one scale tile */
	FP4_SCALE_BYTES = 512,	/* one 128 x 4 UE4M3 scale tile */
	ALIGNMENT = 16,
	REQUESTED = 1
};

/* The backend selector of the native library; see libcublas(3). */
#define BACKEND_ENV "CUBLAS_NATIVE_BACKEND"
/* A filler the library must leave alone. */
#define UNTOUCHED_BYTE 0x5a
#define UNTOUCHED_WORD UINT32_C(0x5a5a5a5a)

struct problem {
	struct lt_fixture f;
	cublasLtMatrixLayout_t cd;
};

/* basalt forwards each entry point through a pointer declared with the
 * calling-convention macro and the parameters of the reference. */
static cublasStatus_t (CUBLASWINAPI *const check_entry)(cublasLtHandle_t,
    cublasLtMatmulDesc_t, cublasLtMatrixLayout_t, cublasLtMatrixLayout_t,
    cublasLtMatrixLayout_t, cublasLtMatrixLayout_t,
    const cublasLtMatmulAlgo_t *, cublasLtMatmulHeuristicResult_t *) =
    cublasLtMatmulAlgoCheck;
static cublasStatus_t (CUBLASWINAPI *const config_entry)(
    const cublasLtMatmulAlgo_t *, cublasLtMatmulAlgoConfigAttributes_t, void *,
    size_t, size_t *) = cublasLtMatmulAlgoConfigGetAttribute;

static _Alignas(ALIGNMENT) unsigned char fp4_scale_a[FP4_SCALE_BYTES];
static _Alignas(ALIGNMENT) unsigned char fp4_scale_b[FP4_SCALE_BYTES];
static const float tensor_scale = 1.0f;

static void
problem_layouts(struct problem *p, cudaDataType in, uint64_t k, int64_t ld,
    cudaDataType out)
{
	CHECK(cublasLtMatrixLayoutCreate(&p->f.ad, in, k, SIDE, ld) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutCreate(&p->f.bd, in, k, SIDE, ld) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatrixLayoutCreate(&p->cd, out, SIDE, SIDE, SIDE) ==
	    CUBLAS_STATUS_SUCCESS);
}

/* The FP8 problem of lt_fp8_test.c: E4M3 TN, tensorwide scales, FP32 D. */
static void
fp8_problem(struct problem *p)
{
	lt_fixture_init(&p->f, &tensor_scale, &tensor_scale, &tensor_scale);
	problem_layouts(p, CUDA_R_8F_E4M3, SIDE, SIDE, CUDA_R_32F);
}

/* An FP4 problem: packed E2M1 TN with one UE4M3 scale tile each. */
static void
fp4_problem(struct problem *p)
{
	const int32_t block = CUBLASLT_MATMUL_MATRIX_SCALE_VEC16_UE4M3;

	lt_fixture_init(&p->f, fp4_scale_a, fp4_scale_b, NULL);
	CHECK(cublasLtMatmulDescSetAttribute(p->f.desc,
	    CUBLASLT_MATMUL_DESC_A_SCALE_MODE, &block, sizeof(block)) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescSetAttribute(p->f.desc,
	    CUBLASLT_MATMUL_DESC_B_SCALE_MODE, &block, sizeof(block)) ==
	    CUBLAS_STATUS_SUCCESS);
	problem_layouts(p, CUDA_R_4F_E2M1, FP4_INNER, FP4_INNER, CUDA_R_32F);
}

/* basalt's prefill product: BF16 TN, FP32 D, 32F compute, no scales. */
static void
bf16_problem(struct problem *p)
{
	lt_fixture_init(&p->f, NULL, NULL, NULL);
	problem_layouts(p, CUDA_R_16BF, SIDE, SIDE, CUDA_R_32F);
}

static void
problem_destroy(const struct problem *p)
{
	CHECK(cublasLtMatrixLayoutDestroy(p->cd) == CUBLAS_STATUS_SUCCESS);
	lt_fixture_destroy(&p->f);
}

static cublasStatus_t
check(const struct problem *p, const cublasLtMatmulAlgo_t *algo,
    cublasLtMatmulHeuristicResult_t *result)
{
	return (check_entry(p->f.handle, p->f.desc, p->f.ad,
	    p->f.bd, p->cd, p->cd, algo, result));
}

static cublasLtMatmulAlgo_t
heuristic_algo(const struct problem *p)
{
	const struct lt_call call = { .cd = p->cd, .dd = p->cd };
	cublasLtMatmulHeuristicResult_t result;
	int found = 0;

	CHECK(lt_fixture_heuristic(&p->f, &call, REQUESTED, &result, &found) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(found == REQUESTED);
	return (result.algo);
}

static void
check_pointer_mode_names(void)
{
	cublasLtMatmulDesc_t desc;
	const cublasLtPointerMode_t device = CUBLASLT_POINTER_MODE_DEVICE;
	int32_t value = -1;

	/* The reference defines the first two as the cuBLAS modes. */
	CHECK((int)CUBLASLT_POINTER_MODE_HOST == (int)CUBLAS_POINTER_MODE_HOST);
	CHECK((int)CUBLASLT_POINTER_MODE_DEVICE ==
	    (int)CUBLAS_POINTER_MODE_DEVICE);
	CHECK(sizeof(device) == sizeof(value));
	CHECK(cublasLtMatmulDescCreate(&desc, CUBLAS_COMPUTE_32F, CUDA_R_32F) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_POINTER_MODE, &value, sizeof(value), NULL) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(value == CUBLASLT_POINTER_MODE_HOST);
	CHECK(cublasLtMatmulDescSetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_POINTER_MODE, &device, sizeof(device)) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasLtMatmulDescGetAttribute(desc,
	    CUBLASLT_MATMUL_DESC_POINTER_MODE, &value, sizeof(value), NULL) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(value == CUBLASLT_POINTER_MODE_DEVICE);
	CHECK(cublasLtMatmulDescDestroy(desc) == CUBLAS_STATUS_SUCCESS);
}

/* The check of an algorithm the library made for this problem. */
static void
check_accepts(const struct problem *p, const cublasLtMatmulAlgo_t *algo)
{
	cublasLtMatmulHeuristicResult_t result;

	memset(&result, UNTOUCHED_BYTE, sizeof(result));
	CHECK(check(p, algo, &result) == CUBLAS_STATUS_SUCCESS);
	CHECK(result.state == CUBLAS_STATUS_SUCCESS);
	CHECK(result.workspaceSize == 0);
	CHECK(result.wavesCount == 0.0f); /* host backend */
	/* The algo field is never updated by the check. */
	for (size_t i = 0; i < sizeof(result.algo.data) /
	    sizeof(result.algo.data[0]); i++)
		CHECK(result.algo.data[i] == UINT64_C(0x5a5a5a5a5a5a5a5a));

	/* algo may point to result->algo. */
	result.algo = *algo;
	CHECK(check(p, &result.algo, &result) == CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(&result.algo, algo, sizeof(*algo)) == 0);
	CHECK(result.state == CUBLAS_STATUS_SUCCESS);
}

static void
check_arguments(const struct problem *p, const cublasLtMatmulAlgo_t *algo)
{
	cublasLtMatmulHeuristicResult_t result;
	struct problem bad;

	bad = *p;
	bad.f.handle = NULL;
	CHECK(check(&bad, algo, &result) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(check(p, NULL, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(check(p, algo, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *p;
	bad.f.desc = NULL;
	CHECK(check(&bad, algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *p;
	bad.f.bd = NULL;
	CHECK(check(&bad, algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *p;
	bad.cd = (cublasLtMatrixLayout_t)p->f.desc;
	CHECK(check(&bad, algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_config(const cublasLtMatmulAlgo_t *algo, int32_t *id)
{
	uint32_t splitk = UNTOUCHED_WORD;
	int basalt_splitk = -1;	/* basalt reads the split count as an int */
	uint64_t wide = 0;
	size_t written = 0;

	CHECK(config_entry(algo,
	    CUBLASLT_ALGO_CONFIG_SPLITK_NUM, NULL, 0, &written) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(written == sizeof(splitk));
	written = 0;
	CHECK(config_entry(algo,
	    CUBLASLT_ALGO_CONFIG_SPLITK_NUM, &splitk, sizeof(splitk),
	    &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(written == sizeof(splitk));
	CHECK(splitk == 0);	/* the native kernels reduce K in one pass: no split */
	CHECK(config_entry(algo,
	    CUBLASLT_ALGO_CONFIG_SPLITK_NUM, &basalt_splitk,
	    sizeof(basalt_splitk), NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(basalt_splitk == 0);

	*id = -1;
	CHECK(config_entry(algo, CUBLASLT_ALGO_CONFIG_ID,
	    NULL, 0, &written) == CUBLAS_STATUS_SUCCESS);
	CHECK(written == sizeof(*id));
	CHECK(config_entry(algo, CUBLASLT_ALGO_CONFIG_ID,
	    id, sizeof(*id), NULL) == CUBLAS_STATUS_SUCCESS);
	CHECK(*id >= 0);

	/* The documented refusals, each leaving the buffer as it was. */
	splitk = UNTOUCHED_WORD;
	CHECK(config_entry(algo,
	    CUBLASLT_ALGO_CONFIG_SPLITK_NUM, NULL, 0, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(config_entry(algo,
	    CUBLASLT_ALGO_CONFIG_SPLITK_NUM, NULL, sizeof(splitk), &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(config_entry(algo,
	    CUBLASLT_ALGO_CONFIG_SPLITK_NUM, &wide, sizeof(wide), &written) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(wide == 0);
	CHECK(config_entry(algo,
	    (cublasLtMatmulAlgoConfigAttributes_t)INT32_MAX, &splitk,
	    sizeof(splitk), &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(config_entry(NULL,
	    CUBLASLT_ALGO_CONFIG_SPLITK_NUM, &splitk, sizeof(splitk),
	    &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(splitk == UNTOUCHED_WORD);
}

static void
check_config_refuses_foreign(void)
{
	const cublasLtMatmulAlgo_t blank = { 0 };
	uint32_t splitk = UNTOUCHED_WORD;
	size_t written = 0;

	/* An algorithm no call of this library initialized. */
	CHECK(config_entry(&blank,
	    CUBLASLT_ALGO_CONFIG_SPLITK_NUM, &splitk, sizeof(splitk),
	    &written) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(splitk == UNTOUCHED_WORD);
}

int
main(int argc, char **argv)
{
	const bool unavailable = argc > 1 && strcmp(argv[1], "unavailable") == 0;
	const cublasLtMatmulAlgo_t blank = { 0 };
	const int32_t device_mode = CUBLASLT_POINTER_MODE_DEVICE;
	cublasLtMatmulHeuristicResult_t result;
	cublasLtMatmulAlgo_t fp8_algo, fp4_algo;
	struct problem fp8, fp4, bf16;
	int32_t fp8_id, fp4_id;

	check_pointer_mode_names();
	check_config_refuses_foreign();
	fp8_problem(&fp8);
	fp4_problem(&fp4);
	bf16_problem(&bf16);

	if (unavailable) {
		/* The algorithm the host backend picks is refused by a
		 * library without device kernels when the device is asked. */
		CHECK(setenv(BACKEND_ENV, "host", 1) == 0);
		fp8_algo = heuristic_algo(&fp8);
		CHECK(setenv(BACKEND_ENV, "device", 1) == 0);
		CHECK(check(&fp8, &fp8_algo, &result) ==
		    CUBLAS_STATUS_NOT_SUPPORTED);
		problem_destroy(&bf16);
		problem_destroy(&fp4);
		problem_destroy(&fp8);
		return (EXIT_SUCCESS);
	}

	fp8_algo = heuristic_algo(&fp8);
	fp4_algo = heuristic_algo(&fp4);
	check_accepts(&fp8, &fp8_algo);
	check_accepts(&fp4, &fp4_algo);
	check_arguments(&fp8, &fp8_algo);

	/* An algorithm made for the other input type does not match. */
	CHECK(check(&fp8, &fp4_algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(check(&fp4, &fp8_algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	/* An algorithm this library never made does not match the descriptors. */
	CHECK(check(&fp8, &blank, &result) == CUBLAS_STATUS_INVALID_VALUE);
	/* basalt's BF16 problem has no native Lt algorithm: an FP8 one does not
	 * match its descriptors. */
	CHECK(check(&bf16, &fp8_algo, &result) == CUBLAS_STATUS_INVALID_VALUE);
	/* Device scalars are refused by the native Lt matmul. */
	CHECK(cublasLtMatmulDescSetAttribute(fp8.f.desc,
	    CUBLASLT_MATMUL_DESC_POINTER_MODE, &device_mode,
	    sizeof(device_mode)) == CUBLAS_STATUS_SUCCESS);
	CHECK(check(&fp8, &fp8_algo, &result) == CUBLAS_STATUS_NOT_SUPPORTED);

	check_config(&fp8_algo, &fp8_id);
	check_config(&fp4_algo, &fp4_id);
	CHECK(fp8_id != fp4_id);

	problem_destroy(&bf16);
	problem_destroy(&fp4);
	problem_destroy(&fp8);
	return (EXIT_SUCCESS);
}
