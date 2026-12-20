/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_VECTOR_DOT_DEVICE_FIXTURE_H
#define CUBLAS_VECTOR_DOT_DEVICE_FIXTURE_H

#include <assert.h>
#include <cuda_runtime_api.h>
#include <cublas_v2.h>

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

#endif
