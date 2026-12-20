/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_DEVICE_COPY_FIXTURE_H
#define CUBLAS_DEVICE_COPY_FIXTURE_H

#include <assert.h>
#include <cuda_runtime_api.h>

static inline void *
fixture_upload(const void *host, size_t bytes, cudaStream_t stream)
{
	void *device;

	assert(cudaMalloc(&device, bytes) == cudaSuccess);
	assert(cudaMemcpyAsync(device, host, bytes, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return (device);
}

static inline void
fixture_receive(void *host, const void *device, size_t bytes, cudaStream_t stream)
{
	assert(cudaMemcpyAsync(host, device, bytes, cudaMemcpyDeviceToHost,
	    stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
}

#endif /* CUBLAS_DEVICE_COPY_FIXTURE_H */
