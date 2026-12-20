/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GEMM_DEVICE_FIXTURE_H
#define CUBLAS_GEMM_DEVICE_FIXTURE_H

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>
#include <cublas_v2.h>

#define CHECK(condition) do {                                           \
	if (!(condition)) {                                             \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,        \
		    #condition);                                        \
		exit(EXIT_FAILURE);                                     \
	}                                                               \
} while (0)

enum gemm_form { SINGLE, STRIDED, POINTERS, FORM_COUNT };
enum { CELL = 1, BATCH_COUNT = 2 };

struct gemm_matrices {
	void *alpha, *beta, *a, *b, *c;
	void *a_array, *b_array, *c_array;
};

struct gemm_device {
	cudaStream_t stream;
	cublasHandle_t handle;
	struct gemm_matrices matrices;
	void *a_array[BATCH_COUNT], *b_array[BATCH_COUNT], *c_array[BATCH_COUNT];
};

static void *
upload(const void *data, size_t bytes, cudaStream_t stream)
{
	void *device;

	CHECK(cudaMalloc(&device, bytes) == cudaSuccess);
	CHECK(cudaMemcpyAsync(device, data, bytes, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return (device);
}

/* Keep the CPU pointer tables live until the asynchronous uploads complete. */
static inline void
open_gemm(struct gemm_device *device, const void *alpha, const void *beta,
    const void *a, const void *b, size_t element_bytes, size_t stride,
    bool reverse)
{
	struct gemm_matrices *m = &device->matrices;
	const size_t step = element_bytes * stride;
	const size_t bytes = BATCH_COUNT * step;

	CHECK(cudaStreamCreate(&device->stream) == cudaSuccess);
	CHECK(cublasCreate(&device->handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetStream(device->handle, device->stream) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetPointerMode(device->handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);

	m->alpha = upload(alpha, element_bytes, device->stream);
	m->beta = upload(beta, element_bytes, device->stream);
	m->a = upload(a, bytes, device->stream);
	m->b = upload(b, bytes, device->stream);
	CHECK(cudaMalloc(&m->c, bytes) == cudaSuccess);

	for (size_t i = 0; i < BATCH_COUNT; i++) {
		const size_t input = reverse ? BATCH_COUNT - 1 - i : i;

		device->a_array[i] = (char *)m->a + input * step;
		device->b_array[i] = (char *)m->b + input * step;
		device->c_array[i] = (char *)m->c + i * step;
	}
	m->a_array = upload(device->a_array, sizeof(device->a_array),
	    device->stream);
	m->b_array = upload(device->b_array, sizeof(device->b_array),
	    device->stream);
	m->c_array = upload(device->c_array, sizeof(device->c_array),
	    device->stream);
}

static inline void
close_gemm(const struct gemm_device *device)
{
	const struct gemm_matrices *m = &device->matrices;
	void *const allocations[] = {m->c_array, m->b_array, m->a_array,
	    m->c, m->b, m->a, m->beta, m->alpha};
	const size_t count = sizeof(allocations) / sizeof(allocations[0]);

	for (size_t i = 0; i < count; i++)
		CHECK(cudaFree(allocations[i]) == cudaSuccess);
	CHECK(cublasDestroy(device->handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaStreamDestroy(device->stream) == cudaSuccess);
}

#endif
