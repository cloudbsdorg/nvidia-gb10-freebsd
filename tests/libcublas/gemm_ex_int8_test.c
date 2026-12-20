/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <stdint.h>

#include "gemm_device_fixture.h"

/* GemmEx mandates four-byte alignment for INT8 A and B and their ld. */
enum { INPUT_ALIGNMENT = 4, INNER = INPUT_ALIGNMENT };
static const _Alignas(INPUT_ALIGNMENT) int8_t left[] = { -4, 5, 8, -7, 0 };
static const _Alignas(INPUT_ALIGNMENT) int8_t right[] = { 3, -2, 6, 1, 0 };
/* FP32 would round this odd integer scale down. */
static const int32_t alpha = INT32_C(16777217);
static const int32_t beta = -2;
static const int32_t initial = 11;
static const int32_t dot_product = 19;

struct gemm_int8 {
	const void *a, *b, *alpha, *beta;
	void *c;
	int lda, ldb;
	cudaDataType_t output;
};

static cublasStatus_t
run(cublasHandle_t handle, const struct gemm_int8 *p)
{
	return (cublasGemmEx(handle, CUBLAS_OP_C, CUBLAS_OP_N, CELL, CELL,
	    INNER, p->alpha, p->a, CUDA_R_8I, p->lda, p->b, CUDA_R_8I,
	    p->ldb, p->beta, p->c, p->output, CELL, CUBLAS_COMPUTE_32I,
	    CUBLAS_GEMM_DEFAULT));
}

static void
check_alignment(cublasHandle_t handle, const struct gemm_int8 *call)
{
	struct gemm_int8 bad = *call;

	bad.a = (const char *)call->a + 1;
	CHECK(run(handle, &bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.b = (const char *)call->b + 1;
	CHECK(run(handle, &bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.lda++;
	CHECK(run(handle, &bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.ldb++;
	CHECK(run(handle, &bad) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_types_and_pointers(cublasHandle_t handle, const struct gemm_int8 *call)
{
	struct gemm_int8 bad = *call;

	bad.output = CUDA_R_32F;
	CHECK(run(handle, &bad) == CUBLAS_STATUS_NOT_SUPPORTED);
	bad = *call;
	bad.alpha = NULL;
	CHECK(run(handle, &bad) == CUBLAS_STATUS_INVALID_VALUE);
	bad = *call;
	bad.c = NULL;
	CHECK(run(handle, &bad) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasGemmEx(handle, CUBLAS_OP_C, CUBLAS_OP_N, INT_MAX,
	    INT_MAX, INNER, call->alpha, call->a, CUDA_R_8I, call->lda,
	    call->b, CUDA_R_8I, call->ldb, call->beta, call->c,
	    CUDA_R_32I, INT_MAX, CUBLAS_COMPUTE_32I, CUBLAS_GEMM_DEFAULT) ==
	    CUBLAS_STATUS_INVALID_VALUE);
}

static void
test_host(void)
{
	cublasHandle_t handle;
	int32_t out = initial;
	const struct gemm_int8 call = {
		.a = left, .b = right, .alpha = &alpha, .beta = &beta,
		.c = &out, .lda = INPUT_ALIGNMENT, .ldb = INPUT_ALIGNMENT,
		.output = CUDA_R_32I,
	};

	CHECK(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(run(handle, &call) == CUBLAS_STATUS_SUCCESS);
	CHECK(out == alpha * dot_product + beta * initial);
	out = initial;
	check_alignment(handle, &call);
	check_types_and_pointers(handle, &call);
	CHECK(out == initial);
	CHECK(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}

static void
test_device(bool fake)
{
	cublasHandle_t handle;
	cudaStream_t stream;
	int32_t out;

	CHECK(cudaStreamCreate(&stream) == cudaSuccess);
	CHECK(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	void *a = upload(left, sizeof(left), stream);
	void *b = upload(right, sizeof(right), stream);
	void *scale = upload(&alpha, sizeof(alpha), stream);
	void *add = upload(&beta, sizeof(beta), stream);
	void *c = upload(&initial, sizeof(initial), stream);
	const struct gemm_int8 call = {
		.a = a, .b = b, .alpha = scale, .beta = add, .c = c,
		.lda = INPUT_ALIGNMENT, .ldb = INPUT_ALIGNMENT,
		.output = CUDA_R_32I,
	};

	check_alignment(handle, &call);
	check_types_and_pointers(handle, &call);
	CHECK(run(handle, &call) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaMemcpyAsync(&out, c, sizeof(out), cudaMemcpyDeviceToHost,
	    stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
	CHECK(out == (fake ? initial : alpha * dot_product + beta * initial));
	CHECK(cudaFree(a) == cudaSuccess);
	CHECK(cudaFree(b) == cudaSuccess);
	CHECK(cudaFree(c) == cudaSuccess);
	CHECK(cudaFree(scale) == cudaSuccess);
	CHECK(cudaFree(add) == cudaSuccess);
	CHECK(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaStreamDestroy(stream) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	CHECK(argc == 2);
	if (strcmp(argv[1], "host") == 0)
		test_host();
	else
		test_device(strcmp(argv[1], "fake") == 0);
	return (EXIT_SUCCESS);
}
