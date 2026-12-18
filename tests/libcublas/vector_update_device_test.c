/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include <cuda_runtime_api.h>

#include "vector_update_fixture.h"

enum operation { UPDATE_AXPY, UPDATE_COPY, UPDATE_SCAL };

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

static cublasStatus_t
call_scaled(cublasHandle_t handle, const struct device_vectors *d,
    enum operation operation, int n, const real *scale)
{
	if (operation == UPDATE_SCAL)
		return (SCAL(handle, n, scale, d->y, STRIDE));
	return (AXPY(handle, n, scale, d->x, -STRIDE, d->y, STRIDE));
}

static void
run_scaled(cublasHandle_t handle, const struct device_vectors *d,
    enum operation operation, bool fake)
{
	const cublasPointerMode_t modes[] = {
		CUBLAS_POINTER_MODE_HOST, CUBLAS_POINTER_MODE_DEVICE
	};
	const real axpy_expected[STORAGE] = {
		[FIRST] = factor * vector_x[LAST] + vector_y[FIRST],
		[1] = PAD_VALUE,
		[MIDDLE] = factor * vector_x[MIDDLE] + vector_y[MIDDLE],
		[MIDDLE + 1] = PAD_VALUE,
		[LAST] = factor * vector_x[FIRST] + vector_y[LAST],
	};
	const real scal_expected[STORAGE] = {
		[FIRST] = factor * vector_y[FIRST], [1] = PAD_VALUE,
		[MIDDLE] = factor * vector_y[MIDDLE], [MIDDLE + 1] = PAD_VALUE,
		[LAST] = factor * vector_y[LAST]
	};
	const real *expected = operation == UPDATE_SCAL ? scal_expected :
	    axpy_expected;
	real result[STORAGE];

	for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		const real *scale = modes[i] == CUBLAS_POINTER_MODE_HOST ? &factor :
		    d->factor;

		assert(cudaMemcpyAsync(d->y, vector_y, sizeof(vector_y),
		    cudaMemcpyHostToDevice, d->stream) == cudaSuccess);
		assert(cublasSetPointerMode(handle, modes[i]) == CUBLAS_STATUS_SUCCESS);
		assert(call_scaled(handle, d, operation, LENGTH, NULL) ==
		    CUBLAS_STATUS_INVALID_VALUE);
		assert(call_scaled(handle, d, operation, 0, scale) ==
		    CUBLAS_STATUS_SUCCESS);
		if (operation == UPDATE_SCAL)
			assert(SCAL(handle, LENGTH, scale, d->y, -STRIDE) ==
			    CUBLAS_STATUS_SUCCESS);
		assert(cudaMalloc(NULL, sizeof(real)) == cudaErrorInvalidValue);
		assert(call_scaled(handle, d, operation, LENGTH, scale) ==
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
    enum operation operation)
{
	cudaStream_t destroyed;
	cublasStatus_t status;

	assert(cudaStreamCreate(&destroyed) == cudaSuccess);
	assert(cublasSetStream(handle, destroyed) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(destroyed) == cudaSuccess);
	if (operation == UPDATE_COPY)
		status = COPY(handle, LENGTH, d->x, STRIDE, d->y, STRIDE);
	else
		status = call_scaled(handle, d, operation, LENGTH, d->factor);
	assert(status == CUBLAS_STATUS_EXECUTION_FAILED);
}

int
main(int argc, char **argv)
{
	const bool fake = argc == 3 && strcmp(argv[2], "fake") == 0;
	struct device_vectors d;
	cublasHandle_t handle;
	enum operation operation;
	const char *name;

	assert(argc == 2 || fake);
	if (strcmp(argv[1], "axpy") == 0) {
		operation = UPDATE_AXPY;
		name = AXPY_NAME;
	} else if (strcmp(argv[1], "copy") == 0) {
		operation = UPDATE_COPY;
		name = COPY_NAME;
	} else if (strcmp(argv[1], "scal") == 0) {
		operation = UPDATE_SCAL;
		name = SCAL_NAME;
	} else {
		return (EXIT_FAILURE);
	}
	assert(cudaStreamCreate(&d.stream) == cudaSuccess);
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetStream(handle, d.stream) == CUBLAS_STATUS_SUCCESS);

	d.x = upload(vector_x, sizeof(vector_x), d.stream);
	d.y = upload(vector_y, sizeof(vector_y), d.stream);
	d.factor = upload(&factor, sizeof(factor), d.stream);
	if (operation == UPDATE_COPY)
		run_copy(handle, &d, fake);
	else
		run_scaled(handle, &d, operation, fake);
	check_launch_error(handle, &d, operation);

	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	assert(cudaFree(d.factor) == cudaSuccess);
	assert(cudaFree(d.y) == cudaSuccess);
	assert(cudaFree(d.x) == cudaSuccess);
	assert(cudaStreamDestroy(d.stream) == cudaSuccess);
	printf("ok   %s %s\n", name, fake ? "fake" : "device");
	return (EXIT_SUCCESS);
}
