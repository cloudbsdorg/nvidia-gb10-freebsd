/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda_runtime_api.h>
#include <cublas_v2.h>

#define CHECK(condition) do {                                             \
	if (!(condition)) {                                               \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,          \
		    #condition);                                          \
		exit(EXIT_FAILURE);                                        \
	}                                                                 \
} while (0)

enum gemm_form { SINGLE, STRIDED, POINTERS, FORM_COUNT };

enum {
	/* Two independent scalar products in each batched call. */
	BATCH = 2
};

struct matrices {
	const double *alpha, *beta, *a, *b;
	double *c;
	const double *const *a_array, *const *b_array;
	double *const *c_array;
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

static cublasStatus_t
run(cublasHandle_t handle, enum gemm_form form, const struct matrices *m)
{
	switch (form) {
	case SINGLE:
		return (cublasDgemm(handle, CUBLAS_OP_N, CUBLAS_OP_N, 1, 1, 1,
		    m->alpha, m->a, 1, m->b, 1, m->beta, m->c, 1));
	case STRIDED:
		return (cublasDgemmStridedBatched(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    1, 1, 1, m->alpha, m->a, 1, 1, m->b, 1, 1, m->beta,
		    m->c, 1, 1, BATCH));
	case POINTERS:
		return (cublasDgemmBatched(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    1, 1, 1, m->alpha, m->a_array, 1, m->b_array, 1, m->beta,
		    m->c_array, 1, BATCH));
	case FORM_COUNT:
		break;
	}
	abort();
}

int
main(int argc, char **argv)
{
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const double host_a[BATCH] = { 1.0 + 0x1p-40, 3.0 };
	const double host_b[BATCH] = { 4.0, 5.0 };
	const double initial[BATCH] = { -7.0, -11.0 };
	/* Both factors lose bits if device pointer mode narrows them. */
	const double alpha = 2.0 + 0x1p-40, beta = 1.0 + 0x1p-42;
	const double *a_array[BATCH], *b_array[BATCH];
	double *c_array[BATCH];
	double result[BATCH];
	cudaStream_t stream;
	cublasHandle_t handle;
	struct matrices device;

	CHECK(cudaStreamCreate(&stream) == cudaSuccess);
	CHECK(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	device.alpha = upload(&alpha, sizeof(alpha), stream);
	device.beta = upload(&beta, sizeof(beta), stream);
	device.a = upload(host_a, sizeof(host_a), stream);
	device.b = upload(host_b, sizeof(host_b), stream);
	device.c = upload(initial, sizeof(initial), stream);

	for (size_t batch = 0; batch < BATCH; batch++) {
		a_array[batch] = device.a + batch;
		b_array[batch] = device.b + batch;
		c_array[batch] = device.c + batch;
	}
	device.a_array = upload(a_array, sizeof(a_array), stream);
	device.b_array = upload(b_array, sizeof(b_array), stream);
	device.c_array = upload(c_array, sizeof(c_array), stream);
	for (enum gemm_form form = SINGLE; form < FORM_COUNT; form++) {
		struct matrices invalid = device;

		CHECK(cudaMemcpyAsync(device.c, initial, sizeof(initial),
		    cudaMemcpyHostToDevice, stream) == cudaSuccess);
		invalid.alpha = NULL;
		CHECK(run(handle, form, &invalid) == CUBLAS_STATUS_INVALID_VALUE);
		CHECK(run(handle, form, &device) == CUBLAS_STATUS_SUCCESS);
		CHECK(cudaMemcpyAsync(result, device.c, sizeof(result),
		    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
		CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
		for (size_t batch = 0; batch < BATCH; batch++) {
			const bool computed = !fake && (form != SINGLE || batch == 0);
			const double expected = computed ?
			    alpha * (host_a[batch] * host_b[batch]) +
			    beta * initial[batch] : initial[batch];

			CHECK(result[batch] == expected);
		}
	}

	CHECK(cudaFree((void *)device.c_array) == cudaSuccess);
	CHECK(cudaFree((void *)device.b_array) == cudaSuccess);
	CHECK(cudaFree((void *)device.a_array) == cudaSuccess);
	CHECK(cudaFree(device.c) == cudaSuccess);
	CHECK(cudaFree((void *)device.b) == cudaSuccess);
	CHECK(cudaFree((void *)device.a) == cudaSuccess);
	CHECK(cudaFree((void *)device.beta) == cudaSuccess);
	CHECK(cudaFree((void *)device.alpha) == cudaSuccess);
	CHECK(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaStreamDestroy(stream) == cudaSuccess);
	return (EXIT_SUCCESS);
}
