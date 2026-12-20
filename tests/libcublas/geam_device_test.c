/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <string.h>

#include <cuda_runtime_api.h>

#include "device_copy_fixture.h"
#include "geam_fixture.h"

struct device_case {
	cublasHandle_t handle;
	cudaStream_t stream;
	scalar *a, *bt, *out;
	bool fake;
};

static void
check_dispatch(const struct device_case *test, const scalar *alpha,
    const scalar *beta)
{
	scalar out[COLS * LD];

	CHECK(cudaMemcpyAsync(test->out, initial, sizeof(initial),
	    cudaMemcpyHostToDevice, test->stream) == cudaSuccess);
	CHECK(GEAM(test->handle, CUBLAS_OP_N, CUBLAS_OP_T, ROWS, COLS, alpha,
	    test->a, LD, beta, test->bt, B_LD, test->out, LD) == CUBLAS_STATUS_SUCCESS);
	fixture_receive(out, test->out, sizeof(out), test->stream);
	if (test->fake)
		CHECK(memcmp(out, initial, sizeof(out)) == 0);
	else
		check_rectangular(out, 90);
}

static void
check_optional(const struct device_case *test, const scalar *alpha)
{
	scalar out[COLS * LD];
	scalar *beta = fixture_upload(&zero, sizeof(zero), test->stream);

	CHECK(cudaMemcpyAsync(test->out, initial, sizeof(initial),
	    cudaMemcpyHostToDevice, test->stream) == cudaSuccess);
	CHECK(GEAM(test->handle, CUBLAS_OP_N, CUBLAS_OP_T, ROWS, COLS, alpha,
	    test->a, LD, beta, NULL, B_LD, test->out, LD) == CUBLAS_STATUS_SUCCESS);
	CHECK(GEAM(test->handle, CUBLAS_OP_N, CUBLAS_OP_T, ROWS, COLS, alpha,
	    test->a, LD, alpha, NULL, B_LD, test->out, LD) == CUBLAS_STATUS_INVALID_VALUE);
	fixture_receive(out, test->out, sizeof(out), test->stream);
	if (test->fake)
		CHECK(memcmp(out, initial, sizeof(out)) == 0);
	else
		CHECK(MATCH(out[0], 2, 0) && MATCH(out[7], 12, 0) && MATCH(out[8], 90, 0));
	CHECK(cudaFree(beta) == cudaSuccess);
}

static void
check_closed_stream(const struct device_case *test, const scalar *alpha,
    const scalar *beta)
{
	cudaStream_t closed;

	CHECK(cudaStreamCreate(&closed) == cudaSuccess);
	CHECK(cudaStreamDestroy(closed) == cudaSuccess);
	CHECK(cublasSetStream(test->handle, closed) == CUBLAS_STATUS_SUCCESS);
	CHECK(GEAM(test->handle, CUBLAS_OP_N, CUBLAS_OP_T, ROWS, COLS, alpha,
	    test->a, LD, beta, test->bt, B_LD, test->out, LD) ==
	    CUBLAS_STATUS_EXECUTION_FAILED);
	CHECK(cublasSetStream(test->handle, test->stream) == CUBLAS_STATUS_SUCCESS);
}

int
main(int argc, char *argv[])
{
	struct device_case test = { .fake = argc > 1 && strcmp(argv[1], "fake") == 0 };

	CHECK(cudaStreamCreate(&test.stream) == cudaSuccess);
	CHECK(cublasCreate(&test.handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetStream(test.handle, test.stream) == CUBLAS_STATUS_SUCCESS);
	test.a = fixture_upload(input_a, sizeof(input_a), test.stream);
	test.bt = fixture_upload(input_bt, sizeof(input_bt), test.stream);
	test.out = fixture_upload(initial, sizeof(initial), test.stream);
	CHECK(GEAM(test.handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &one,
	    NULL, LD, &zero, NULL, LD, test.out, LD) == CUBLAS_STATUS_INVALID_VALUE);
	check_dispatch(&test, &two, &neg);
	scalar *alpha = fixture_upload(&two, sizeof(two), test.stream);
	scalar *beta = fixture_upload(&neg, sizeof(neg), test.stream);

	CHECK(cublasSetPointerMode(test.handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	check_dispatch(&test, alpha, beta);
	check_optional(&test, alpha);
	if (test.fake)
		check_closed_stream(&test, alpha, beta);
	CHECK(cudaFree(beta) == cudaSuccess);
	CHECK(cudaFree(alpha) == cudaSuccess);
	CHECK(cudaFree(test.out) == cudaSuccess);
	CHECK(cudaFree(test.bt) == cudaSuccess);
	CHECK(cudaFree(test.a) == cudaSuccess);
	CHECK(cublasDestroy(test.handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaStreamDestroy(test.stream) == cudaSuccess);
	return (EXIT_SUCCESS);
}
