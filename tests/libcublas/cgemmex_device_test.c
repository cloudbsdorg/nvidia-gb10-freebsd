/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <string.h>

#include <cuda_runtime_api.h>

#include "cgemmex_fixture.h"

struct device_test {
	cublasHandle_t handle;
	cudaStream_t stream;
	bool fake;
};

static void *
upload(const void *data, size_t size, cudaStream_t stream)
{
	void *device;

	CHECK(cudaMalloc(&device, size) == cudaSuccess);
	CHECK(cudaMemcpyAsync(device, data, size, cudaMemcpyHostToDevice, stream)
	    == cudaSuccess);
	return (device);
}

static void
check_result(const struct device_test *test, const struct gemm_case *job)
{
	cuComplex result[C_LD];

	CHECK(cudaMemcpyAsync(result, job->c, sizeof(result), cudaMemcpyDeviceToHost,
	    test->stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(test->stream) == cudaSuccess);
	if (test->fake)
		CHECK(memcmp(result, initial, sizeof(result)) == 0);
	else
		check_output(result, 1);
}

static void
check_pointer_modes(const struct device_test *test, const struct gemm_case *job)
{
	CHECK(cublasSetPointerMode(test->handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(typed_gemm(job, &alpha, &beta) == CUBLAS_STATUS_SUCCESS);
	check_result(test, job);

	cuComplex *device_alpha = upload(&alpha, sizeof(alpha), test->stream);
	cuComplex *device_beta = upload(&beta, sizeof(beta), test->stream);

	CHECK(cudaMemcpyAsync(job->c, initial, sizeof(initial), cudaMemcpyHostToDevice,
	    test->stream) == cudaSuccess);
	CHECK(cublasSetPointerMode(test->handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(typed_gemm(job, device_alpha, device_beta) == CUBLAS_STATUS_SUCCESS);
	check_result(test, job);
	CHECK(cudaFree(device_beta) == cudaSuccess);
	CHECK(cudaFree(device_alpha) == cudaSuccess);
}

int
main(int argc, char *argv[])
{
	struct device_test test = { .fake = argc > 1 && strcmp(argv[1], "fake") == 0 };

	CHECK(cudaStreamCreate(&test.stream) == cudaSuccess);
	CHECK(cublasCreate(&test.handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetStream(test.handle, test.stream) == CUBLAS_STATUS_SUCCESS);
	void *a = upload(a_byte, sizeof(a_byte), test.stream);
	void *b = upload(b_byte, sizeof(b_byte), test.stream);
	cuComplex *c = upload(initial, sizeof(initial), test.stream);
	struct gemm_case job = { test.handle, a, b, c, CUDA_C_8I };

	check_pointer_modes(&test, &job);
	CHECK(cudaFree(a) == cudaSuccess);
	CHECK(cudaFree(b) == cudaSuccess);
	a = upload(a_float, sizeof(a_float), test.stream);
	b = upload(b_float, sizeof(b_float), test.stream);
	job.a = a;
	job.b = b;
	job.dtype = CUDA_C_32F;
	CHECK(cudaMemcpyAsync(c, initial, sizeof(initial), cudaMemcpyHostToDevice,
	    test.stream) == cudaSuccess);
	check_pointer_modes(&test, &job);

	CHECK(cudaFree(a) == cudaSuccess);
	CHECK(cudaFree(b) == cudaSuccess);
	CHECK(cudaFree(c) == cudaSuccess);
	CHECK(cublasDestroy(test.handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaStreamDestroy(test.stream) == cudaSuccess);
	return (EXIT_SUCCESS);
}
