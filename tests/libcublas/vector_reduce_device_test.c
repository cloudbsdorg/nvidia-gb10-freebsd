/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <float.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cublas_v2.h>
#include <cuda_runtime_api.h>

#define CHECK(condition) do {                                           \
	if (!(condition)) {                                             \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,        \
		    #condition);                                        \
		exit(EXIT_FAILURE);                                     \
	}                                                               \
} while (0)

#ifdef VECTOR_TEST_DOUBLE
typedef double real;
#define AMAX cublasIdamax
#define ASUM cublasDasum
#define REAL_EPSILON DBL_EPSILON
#else
typedef float real;
#define AMAX cublasIsamax
#define ASUM cublasSasum
#define REAL_EPSILON FLT_EPSILON
#endif

/* Compare both operations over the same positive, nonunit increment. */
enum {
	COUNT = 3,
	STRIDE = 2,
	MIDDLE = STRIDE,
	LAST = (COUNT - 1) * STRIDE,
	STORAGE = LAST + 1,
	FIRST_MAX_INDEX = 2
};

static const real padding = -999;
static const real maximum = 8;
static const int invalid_index = -1;

static void
prepare(cudaStream_t stream, void **vector, void **index, void **sum)
{
	const real host[STORAGE] = {
		[0] = 1, [1] = padding, [MIDDLE] = -maximum,
		[MIDDLE + 1] = padding, [LAST] = maximum
	};

	CHECK(cudaMalloc(vector, sizeof(host)) == cudaSuccess);
	CHECK(cudaMalloc(index, sizeof(invalid_index)) == cudaSuccess);
	CHECK(cudaMalloc(sum, sizeof(padding)) == cudaSuccess);
	CHECK(cudaMemcpyAsync(*vector, host, sizeof(host), cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	CHECK(cudaMemcpyAsync(*index, &invalid_index, sizeof(invalid_index),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	CHECK(cudaMemcpyAsync(*sum, &padding, sizeof(padding), cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
}

static void
check_invalid(cublasHandle_t handle, const void *vector, void *device_index,
    void *device_sum)
{
	CHECK(AMAX(NULL, COUNT, vector, STRIDE, device_index) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(ASUM(NULL, COUNT, vector, STRIDE, device_sum) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(AMAX(handle, COUNT, vector, STRIDE, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(ASUM(handle, COUNT, vector, STRIDE, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(AMAX(handle, COUNT, NULL, STRIDE, device_index) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(ASUM(handle, COUNT, NULL, STRIDE, device_sum) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(AMAX(handle, INT_MAX, vector, INT_MAX, device_index) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(ASUM(handle, INT_MAX, vector, INT_MAX, device_sum) ==
	    CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_launch_failure(cublasHandle_t handle, cudaStream_t stream, const void *vector,
    void *device_index, void *device_sum)
{
	cudaStream_t destroyed;

	CHECK(cudaStreamCreate(&destroyed) == cudaSuccess);
	CHECK(cublasSetStream(handle, destroyed) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaStreamDestroy(destroyed) == cudaSuccess);
	CHECK(AMAX(handle, COUNT, vector, STRIDE, device_index) ==
	    CUBLAS_STATUS_EXECUTION_FAILED);
	CHECK(ASUM(handle, COUNT, vector, STRIDE, device_sum) ==
	    CUBLAS_STATUS_EXECUTION_FAILED);

	real sum = padding;
	int index = invalid_index;

	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(AMAX(handle, COUNT, vector, STRIDE, &index) ==
	    CUBLAS_STATUS_EXECUTION_FAILED);
	CHECK(ASUM(handle, COUNT, vector, STRIDE, &sum) ==
	    CUBLAS_STATUS_EXECUTION_FAILED);
	CHECK(index == invalid_index);
	CHECK(sum == padding);
	CHECK(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
}

static void
check_device_results(cublasHandle_t handle, cudaStream_t stream, const void *vector,
    void *device_index, void *device_sum, bool fake)
{
	const real expected = 1 + maximum + maximum;
	int index;
	real sum;

	CHECK(AMAX(handle, COUNT, vector, STRIDE, device_index) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(ASUM(handle, COUNT, vector, STRIDE, device_sum) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cudaMemcpyAsync(&index, device_index, sizeof(index),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	CHECK(cudaMemcpyAsync(&sum, device_sum, sizeof(sum),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
	CHECK(index == (fake ? invalid_index : FIRST_MAX_INDEX));
	CHECK(sum == (fake ? padding : expected));

	CHECK(AMAX(handle, 0, NULL, STRIDE, device_index) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(ASUM(handle, COUNT, NULL, 0, device_sum) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaMemcpyAsync(&index, device_index, sizeof(index),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	CHECK(cudaMemcpyAsync(&sum, device_sum, sizeof(sum),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
	if (!fake) {
		CHECK(index == 0);
		CHECK(sum == 0);
	}
}

static void
check_host_results(cublasHandle_t handle, cudaStream_t stream, void *vector,
    bool fake)
{
	const real precise = 1 + REAL_EPSILON;
	const real host[STORAGE] = {
		[0] = -1, [1] = padding, [MIDDLE] = 0,
		[MIDDLE + 1] = padding, [LAST] = precise
	};
	int index = invalid_index;
	real sum = padding;

	CHECK(cudaMemcpyAsync(vector, host, sizeof(host), cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(AMAX(handle, COUNT, vector, STRIDE, &index) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(ASUM(handle, 1, (real *)vector + LAST, 1, &sum) ==
	    CUBLAS_STATUS_SUCCESS);
	if (!fake) {
		CHECK(index == COUNT);
		CHECK(sum == precise);
	}
	CHECK(AMAX(handle, COUNT, NULL, -STRIDE, &index) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(ASUM(handle, 0, NULL, STRIDE, &sum) == CUBLAS_STATUS_SUCCESS);
	CHECK(index == 0);
	CHECK(sum == 0);
	CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
}

int
main(int argc, char *argv[])
{
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const bool invalid_only = argc > 1 && strcmp(argv[1], "invalid") == 0;
	cublasHandle_t handle;
	cudaStream_t stream;
	void *vector, *device_index, *device_sum;

	CHECK(cudaStreamCreate(&stream) == cudaSuccess);
	CHECK(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	prepare(stream, &vector, &device_index, &device_sum);
	check_invalid(handle, vector, device_index, device_sum);
	if (!invalid_only) {
		check_device_results(handle, stream, vector, device_index, device_sum, fake);
		check_host_results(handle, stream, vector, fake);
		CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
		    CUBLAS_STATUS_SUCCESS);
		check_launch_failure(handle, stream, vector, device_index, device_sum);
	}

	CHECK(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaFree(device_sum) == cudaSuccess);
	CHECK(cudaFree(device_index) == cudaSuccess);
	CHECK(cudaFree(vector) == cudaSuccess);
	CHECK(cudaStreamDestroy(stream) == cudaSuccess);
	return (EXIT_SUCCESS);
}
