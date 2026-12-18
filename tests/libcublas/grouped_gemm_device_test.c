/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <cublas_v2.h>
#include <cuda_runtime_api.h>

enum { GROUPS = 2, FIRST_GROUP_SIZE = 2, SECOND_GROUP_SIZE = 1,
    MATRICES = FIRST_GROUP_SIZE + SECOND_GROUP_SIZE };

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
fp64_group(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const double a = 1.0 + 0x1p-40, b = 2.0, initial = 3.0;
	const double alpha = 1.0 + 0x1p-41, beta = 1.0 + 0x1p-42;
	const double expected = alpha * (a * b) + beta * initial;
	const int one = 1;
	const cublasOperation_t op = CUBLAS_OP_N;
	const void *ap[] = { upload(&a, sizeof(a), stream) };
	const void *bp[] = { upload(&b, sizeof(b), stream) };
	void *cp[] = { upload(&initial, sizeof(initial), stream) };
	const void *const *da = upload(ap, sizeof(ap), stream);
	const void *const *db = upload(bp, sizeof(bp), stream);
	void *const *dc = upload(cp, sizeof(cp), stream);
	double result;

	assert(cublasGemmGroupedBatchedEx(handle, &op, &op, &one, &one, &one,
	    &alpha, da, CUDA_R_64F, &one, db, CUDA_R_64F, &one, &beta, dc,
	    CUDA_R_64F, &one, one, &one, CUBLAS_COMPUTE_64F_PEDANTIC) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(cudaMemcpyAsync(&result, cp[0], sizeof(result), cudaMemcpyDeviceToHost,
	    stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	assert(result == (fake ? initial : expected));

	assert(cudaFree((void *)da) == cudaSuccess);
	assert(cudaFree((void *)db) == cudaSuccess);
	assert(cudaFree((void *)dc) == cudaSuccess);
	assert(cudaFree((void *)ap[0]) == cudaSuccess);
	assert(cudaFree((void *)bp[0]) == cudaSuccess);
	assert(cudaFree(cp[0]) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	/* Each scalar, matrix pointer and output differs between batches. */
	const float a[MATRICES] = { 2.0f, 3.0f, 4.0f };
	const float b[MATRICES] = { 5.0f, 6.0f, 7.0f };
	float out[MATRICES] = { 1.0f, 2.0f, 3.0f };
	const float expected[MATRICES] = { 10.0f, 18.0f, 59.0f };
	const float uncomputed[MATRICES] = { 1.0f, 2.0f, 3.0f };
	const float alpha[GROUPS] = { 1.0f, 2.0f }, beta[GROUPS] = { 0.0f, 1.0f };
	const int shape[GROUPS] = { 1, 1 };
	const int sizes[GROUPS] = { FIRST_GROUP_SIZE, SECOND_GROUP_SIZE };
	const int invalid_size[GROUPS] = { FIRST_GROUP_SIZE, -1 };
	const int wide_columns[GROUPS] = { 1, INT_MAX };
	const cublasOperation_t ops[GROUPS] = { CUBLAS_OP_N, CUBLAS_OP_N };
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const void *ap[MATRICES], *bp[MATRICES];
	void *cp[MATRICES];
	cublasHandle_t handle;
	cudaStream_t stream;
	const void *const *da, *const *db;
	void *const *dc;
	float *av, *bv, *cv;

	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	av = upload(a, sizeof(a), stream);
	bv = upload(b, sizeof(b), stream);
	cv = upload(out, sizeof(out), stream);
	for (size_t i = 0; i < MATRICES; i++) {
		ap[i] = &av[i];
		bp[i] = &bv[i];
		cp[i] = &cv[i];
	}
	da = upload(ap, sizeof(ap), stream);
	db = upload(bp, sizeof(bp), stream);
	dc = upload(cp, sizeof(cp), stream);

	assert(cublasGemmGroupedBatchedEx(handle, ops, ops, shape, shape, shape,
	    alpha, da, CUDA_R_32F, shape, db, CUDA_R_32F, shape, beta, dc,
	    CUDA_R_32F, shape, GROUPS, invalid_size, CUBLAS_COMPUTE_32F) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	/* The second group exceeds the device grid limit. Neither may launch. */
	assert(cublasGemmGroupedBatchedEx(handle, ops, ops, shape, wide_columns, shape,
	    alpha, da, CUDA_R_32F, shape, db, CUDA_R_32F, shape, beta, dc,
	    CUDA_R_32F, shape, GROUPS, sizes, CUBLAS_COMPUTE_32F) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	/* The GEMM launch reports its own status and leaves a prior error. */
	if (fake)
		assert(cudaGetDevice(NULL) == cudaErrorInvalidValue);
	assert(cublasGemmGroupedBatchedEx(handle, ops, ops, shape, shape, shape,
	    alpha, da, CUDA_R_32F, shape, db, CUDA_R_32F, shape, beta, dc,
	    CUDA_R_32F, shape, GROUPS, sizes, CUBLAS_COMPUTE_32F) ==
	    CUBLAS_STATUS_SUCCESS);
	if (fake)
		assert(cudaGetLastError() == cudaErrorInvalidValue);
	assert(cudaMemcpyAsync(out, cv, sizeof(out), cudaMemcpyDeviceToHost,
	    stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	for (size_t i = 0; i < MATRICES; i++)
		assert(out[i] == (fake ? uncomputed[i] : expected[i]));
	fp64_group(handle, stream, fake);

	assert(cudaFree((void *)da) == cudaSuccess);
	assert(cudaFree((void *)db) == cudaSuccess);
	assert(cudaFree((void *)dc) == cudaSuccess);
	assert(cudaFree(av) == cudaSuccess);
	assert(cudaFree(bv) == cudaSuccess);
	assert(cudaFree(cv) == cudaSuccess);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
	return (EXIT_SUCCESS);
}
