/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <string.h>

#include <cuda_runtime_api.h>

#include "lt_transform_fixture.h"

enum { ROWS = 2, COLS = 3, CELLS = ROWS * COLS };
static const float alpha = 2.0f, beta = 0.0f;

static void *
upload(const void *data, size_t bytes, cudaStream_t stream)
{
	void *device;

	CHECK(cudaMalloc(&device, bytes) == cudaSuccess);
	CHECK(cudaMemcpyAsync(device, data, bytes, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return (device);
}

static void
check_result(const struct transform_call *call, bool fake)
{
	const float expected[CELLS] = { 2.0f, 8.0f, 4.0f, 10.0f, 6.0f, 12.0f };
	float result[CELLS];

	CHECK(cudaMemcpyAsync(result, call->c, sizeof(result),
	    cudaMemcpyDeviceToHost, call->stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(call->stream) == cudaSuccess);
	for (size_t i = 0; i < CELLS; i++)
		CHECK(result[i] == (fake ? 0.0f : expected[i]));
}

static void
check_stream(const struct transform_call *call)
{
	cudaStream_t closed;
	struct transform_call bad = *call;

	CHECK(cudaStreamCreate(&closed) == cudaSuccess);
	CHECK(cudaStreamDestroy(closed) == cudaSuccess);
	bad.stream = closed;
	CHECK(transform(&bad) == CUBLAS_STATUS_EXECUTION_FAILED);
	(void)cudaGetLastError();
}

static void
check_device_scalars(struct transform_call *call, bool fake)
{
	void *const device_alpha = upload(&alpha, sizeof(alpha), call->stream);
	void *const device_beta = upload(&beta, sizeof(beta), call->stream);

	transform_attribute(call->desc, CUBLASLT_MATRIX_TRANSFORM_DESC_POINTER_MODE,
	    CUBLASLT_POINTER_MODE_DEVICE);
	call->alpha = device_alpha;
	call->beta = device_beta;
	CHECK(cudaMemsetAsync(call->c, 0, CELLS * sizeof(float), call->stream) ==
	    cudaSuccess);
	CHECK(transform(call) == CUBLAS_STATUS_SUCCESS);
	check_result(call, fake);

	struct transform_call optional = *call;

	optional.b = NULL;
	optional.bd = NULL;
	optional.beta = device_alpha;
	CHECK(transform(&optional) == CUBLAS_STATUS_INVALID_VALUE);
	optional.beta = &beta;
	CHECK(transform(&optional) == CUBLAS_STATUS_EXECUTION_FAILED);
	(void)cudaGetLastError();
	optional.beta = device_beta;
	CHECK(cudaMemsetAsync(call->c, 0, CELLS * sizeof(float), call->stream) ==
	    cudaSuccess);
	CHECK(transform(&optional) == CUBLAS_STATUS_SUCCESS);
	check_result(call, fake);
	CHECK(cudaFree(device_beta) == cudaSuccess);
	CHECK(cudaFree(device_alpha) == cudaSuccess);
}

int
main(int argc, char *argv[])
{
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const bool arch_mismatch = argc > 1 && strcmp(argv[1], "arch-mismatch") == 0;
	const float a[CELLS] = { 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f };
	const float zeros[CELLS] = { 0 };
	struct transform_call call = { .alpha = &alpha, .beta = &beta };
	void *device_a;

	CHECK(cudaStreamCreate(&call.stream) == cudaSuccess);
	device_a = upload(a, sizeof(a), call.stream);
	call.a = call.b = device_a;
	call.c = upload(zeros, sizeof(zeros), call.stream);
	transform_open(&call, CUDA_R_32F);
	call.ad = transform_layout(CUDA_R_32F, ROWS, COLS, COLS, CUBLASLT_ORDER_ROW);
	call.bd = transform_layout(CUDA_R_32F, ROWS, COLS, COLS, CUBLASLT_ORDER_ROW);
	call.cd = transform_layout(CUDA_R_32F, ROWS, COLS, ROWS, CUBLASLT_ORDER_COL);
	if (arch_mismatch) {
		const cublasStatus_t status = transform(&call);

		CHECK(cudaGetLastError() == cudaErrorNoKernelImageForDevice);
		CHECK(status == CUBLAS_STATUS_ARCH_MISMATCH);
	} else {
		check_stream(&call);
		CHECK(cudaGetDevice(NULL) == cudaErrorInvalidValue);
		CHECK(transform(&call) == CUBLAS_STATUS_SUCCESS);
		CHECK(cudaPeekAtLastError() == cudaErrorInvalidValue);
		(void)cudaGetLastError();
		check_result(&call, fake);
		check_device_scalars(&call, fake);
	}
	transform_close(&call);
	CHECK(cudaFree(call.c) == cudaSuccess);
	CHECK(cudaFree(device_a) == cudaSuccess);
	CHECK(cudaStreamDestroy(call.stream) == cudaSuccess);
	return (EXIT_SUCCESS);
}
