/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_SOLVER_DEVICE_FIXTURE_H
#define CUBLAS_SOLVER_DEVICE_FIXTURE_H

#include <cassert>
#include <cstddef>
#include <cstring>
#include <initializer_list>

#include <cuda_runtime_api.h>
#include <cublas_v2.h>

template<typename T>
static T *
upload(const T *data, size_t count, cudaStream_t stream)
{
	void *device;
	const size_t bytes = count * sizeof(T);

	assert(cudaMalloc(&device, bytes) == cudaSuccess);
	assert(cudaMemcpyAsync(device, data, bytes, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return static_cast<T *>(device);
}

template<typename T>
static T *
upload(const T &value, cudaStream_t stream)
{
	return upload(&value, 1, stream);
}

template<typename T>
static void
download(T *result, const T *device, size_t count, cudaStream_t stream)
{
	assert(cudaMemcpyAsync(result, device, count * sizeof(T),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
}

template<typename T>
static void
download(T &result, const T *device, cudaStream_t stream)
{
	download(&result, device, 1, stream);
}

template<typename T>
static void
receive(T *result, const T *device, size_t count, cudaStream_t stream)
{
	download(result, device, count, stream);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
}

template<typename T>
static void
receive(T &result, const T *device, cudaStream_t stream)
{
	receive(&result, device, 1, stream);
}

template<typename Attempt>
static void
expect_closed_stream_failure(cublasHandle_t handle, cudaStream_t stream,
    Attempt attempt)
{
	cudaStream_t closed;

	assert(cudaStreamCreate(&closed) == cudaSuccess);
	assert(cudaStreamDestroy(closed) == cudaSuccess);
	assert(cublasSetStream(handle, closed) == CUBLAS_STATUS_SUCCESS);
	assert(attempt() == CUBLAS_STATUS_EXECUTION_FAILED);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
}

using SolverDeviceTest = void (*)(cublasHandle_t, cudaStream_t, bool);

static inline int
run_solver_device_fixture(int argc, char **argv, cublasPointerMode_t mode,
    std::initializer_list<SolverDeviceTest> tests)
{
	const bool fake = argc > 1 && std::strcmp(argv[1], "fake") == 0;
	cublasHandle_t handle;
	cudaStream_t stream;

	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetPointerMode(handle, mode) == CUBLAS_STATUS_SUCCESS);
	for (const auto test : tests)
		test(handle, stream, fake);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
	return (0);
}

static inline int
run_solver_device_fixture(int argc, char **argv, SolverDeviceTest test)
{
	return run_solver_device_fixture(argc, argv, CUBLAS_POINTER_MODE_HOST,
	    {test});
}

#endif /* CUBLAS_SOLVER_DEVICE_FIXTURE_H */
