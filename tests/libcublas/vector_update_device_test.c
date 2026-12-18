/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include <cuda_runtime_api.h>

#include "vector_update_fixture.h"

struct device_vectors {
	real *x, *y, *factor;
	cudaStream_t stream;
};

static void *
upload(const void *source, size_t bytes, cudaStream_t stream)
{
	void *device;

	assert(cudaMalloc(&device, bytes) == cudaSuccess);
	assert(cudaMemcpyAsync(device, source, bytes, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return (device);
}

static void
download(const struct device_vectors *d, real *result)
{
	assert(cudaMemcpyAsync(result, d->y, sizeof(vector_y), cudaMemcpyDeviceToHost,
	    d->stream) == cudaSuccess);
	assert(cudaStreamSynchronize(d->stream) == cudaSuccess);
}

static void
run_axpy(cublasHandle_t handle, const struct device_vectors *d, bool fake)
{
	const cublasPointerMode_t modes[] = {
		CUBLAS_POINTER_MODE_HOST, CUBLAS_POINTER_MODE_DEVICE
	};
	const real expected[STORAGE] = {
		[FIRST] = factor * vector_x[LAST] + vector_y[FIRST],
		[1] = PAD_VALUE,
		[MIDDLE] = factor * vector_x[MIDDLE] + vector_y[MIDDLE],
		[MIDDLE + 1] = PAD_VALUE,
		[LAST] = factor * vector_x[FIRST] + vector_y[LAST],
	};
	real result[STORAGE];

	for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		const real *scale = modes[i] == CUBLAS_POINTER_MODE_HOST ? &factor :
		    d->factor;

		assert(cudaMemcpyAsync(d->y, vector_y, sizeof(vector_y),
		    cudaMemcpyHostToDevice, d->stream) == cudaSuccess);
		assert(cublasSetPointerMode(handle, modes[i]) == CUBLAS_STATUS_SUCCESS);
		assert(AXPY(handle, LENGTH, NULL, d->x, -STRIDE, d->y, STRIDE) ==
		    CUBLAS_STATUS_INVALID_VALUE);
		assert(AXPY(handle, 0, scale, d->x, -STRIDE, d->y, STRIDE) ==
		    CUBLAS_STATUS_SUCCESS);
		assert(cudaMalloc(NULL, sizeof(real)) == cudaErrorInvalidValue);
		assert(AXPY(handle, LENGTH, scale, d->x, -STRIDE, d->y, STRIDE) ==
		    CUBLAS_STATUS_SUCCESS);
		assert(cudaGetLastError() == cudaErrorInvalidValue);
		download(d, result);
		expect_storage(result, fake ? vector_y : expected);
	}
}

static void
run_copy(cublasHandle_t handle, const struct device_vectors *d, bool fake)
{
	const real expected[STORAGE] = {
		[FIRST] = vector_x[LAST], [1] = PAD_VALUE,
		[MIDDLE] = vector_x[MIDDLE], [MIDDLE + 1] = PAD_VALUE,
		[LAST] = vector_x[FIRST]
	};
	real result[STORAGE];

	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(COPY(handle, LENGTH, d->x, 0, d->y, -STRIDE) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(cudaMalloc(NULL, sizeof(real)) == cudaErrorInvalidValue);
	assert(COPY(handle, LENGTH, d->x, STRIDE, d->y, -STRIDE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(cudaGetLastError() == cudaErrorInvalidValue);
	download(d, result);
	expect_storage(result, fake ? vector_y : expected);
}

static void
check_launch_error(cublasHandle_t handle, const struct device_vectors *d,
    bool axpy)
{
	cudaStream_t destroyed;
	cublasStatus_t status;

	assert(cudaStreamCreate(&destroyed) == cudaSuccess);
	assert(cublasSetStream(handle, destroyed) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(destroyed) == cudaSuccess);
	if (axpy)
		status = AXPY(handle, LENGTH, d->factor, d->x, STRIDE, d->y, STRIDE);
	else
		status = COPY(handle, LENGTH, d->x, STRIDE, d->y, STRIDE);
	assert(status == CUBLAS_STATUS_EXECUTION_FAILED);
}

int
main(int argc, char **argv)
{
	const bool fake = argc == 3 && strcmp(argv[2], "fake") == 0;
	struct device_vectors d;
	cublasHandle_t handle;
	bool axpy;

	assert(argc == 2 || fake);
	axpy = strcmp(argv[1], "axpy") == 0;
	assert(axpy || strcmp(argv[1], "copy") == 0);
	assert(cudaStreamCreate(&d.stream) == cudaSuccess);
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetStream(handle, d.stream) == CUBLAS_STATUS_SUCCESS);

	d.x = upload(vector_x, sizeof(vector_x), d.stream);
	d.y = upload(vector_y, sizeof(vector_y), d.stream);
	d.factor = upload(&factor, sizeof(factor), d.stream);
	if (axpy)
		run_axpy(handle, &d, fake);
	else
		run_copy(handle, &d, fake);
	check_launch_error(handle, &d, axpy);

	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	assert(cudaFree(d.factor) == cudaSuccess);
	assert(cudaFree(d.y) == cudaSuccess);
	assert(cudaFree(d.x) == cudaSuccess);
	assert(cudaStreamDestroy(d.stream) == cudaSuccess);
	printf("ok   %s %s\n", axpy ? AXPY_NAME : COPY_NAME, fake ? "fake" : "device");
	return (EXIT_SUCCESS);
}
