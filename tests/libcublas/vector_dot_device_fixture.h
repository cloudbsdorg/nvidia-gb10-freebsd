/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_VECTOR_DOT_DEVICE_FIXTURE_H
#define CUBLAS_VECTOR_DOT_DEVICE_FIXTURE_H

#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include <cuda_runtime_api.h>
#include <cublas_v2.h>

struct dot_test_mode {
	bool fake, invalid_only;
};

static inline struct dot_test_mode
read_dot_test_mode(int argc, char **argv)
{
	return ((struct dot_test_mode){
		.fake = argc > 1 && strcmp(argv[1], "fake") == 0,
		.invalid_only = argc > 1 && strcmp(argv[1], "invalid") == 0
	});
}

static inline void *
open_dot_device(cublasHandle_t handle, cudaStream_t *stream,
    const void *initial, size_t bytes)
{
	void *device;

	assert(cudaStreamCreate(stream) == cudaSuccess);
	assert(cublasSetStream(handle, *stream) == CUBLAS_STATUS_SUCCESS);
	assert(cudaMalloc(&device, bytes) == cudaSuccess);
	assert(cudaMemcpyAsync(device, initial, bytes, cudaMemcpyHostToDevice,
	    *stream) == cudaSuccess);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	return (device);
}

static inline void
read_dot_results(cudaStream_t stream, void *out, const void *device,
    size_t bytes)
{
	assert(cudaMemcpyAsync(out, device, bytes, cudaMemcpyDeviceToHost,
	    stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
}

static inline void
close_dot_stream(cublasHandle_t handle)
{
	cudaStream_t closed;

	assert(cudaStreamCreate(&closed) == cudaSuccess);
	assert(cublasSetStream(handle, closed) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(closed) == cudaSuccess);
}

/* Observe the failed result through the unrelated live stream. */
#define CHECK_CLOSED_UNARY_REDUCTION(OP, H, LIVE_STREAM, N, X, INC,            \
    HOST_OUT, DEVICE_OUT) do {                                                 \
	unsigned char before[sizeof(*(DEVICE_OUT))];                           \
	unsigned char after[sizeof(*(DEVICE_OUT))];                            \
	read_dot_results(LIVE_STREAM, before, DEVICE_OUT, sizeof(before));     \
	close_dot_stream(H);                                                   \
	assert(OP(H, N, X, INC, &(HOST_OUT)) == CUBLAS_STATUS_EXECUTION_FAILED); \
	assert(cublasSetPointerMode(H, CUBLAS_POINTER_MODE_DEVICE) ==          \
	    CUBLAS_STATUS_SUCCESS);                                            \
	assert(OP(H, N, X, INC, DEVICE_OUT) == CUBLAS_STATUS_EXECUTION_FAILED); \
	read_dot_results(LIVE_STREAM, after, DEVICE_OUT, sizeof(after));       \
	assert(memcmp(before, after, sizeof(before)) == 0);                    \
} while (0)

#endif
