/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "gemm_device_fixture.h"

static cublasStatus_t
run(cublasHandle_t handle, enum gemm_form form, const struct gemm_matrices *m)
{
	switch (form) {
	case SINGLE:
		return (cublasGemmEx(handle, CUBLAS_OP_N, CUBLAS_OP_N, 1, 1, 1,
		    m->alpha, m->a, CUDA_R_32F, 1, m->b, CUDA_R_32F, 1, m->beta,
		    m->c, CUDA_R_32F, 1, CUBLAS_COMPUTE_32F, CUBLAS_GEMM_DEFAULT));
	case STRIDED:
		return (cublasGemmStridedBatchedEx(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    1, 1, 1, m->alpha, m->a, CUDA_R_32F, 1, 1, m->b, CUDA_R_32F,
		    1, 1, m->beta, m->c, CUDA_R_32F, 1, 1, BATCH_COUNT,
		    CUBLAS_COMPUTE_32F, CUBLAS_GEMM_DEFAULT));
	case POINTERS:
		return (cublasGemmBatchedEx(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    1, 1, 1, m->alpha, m->a_array, CUDA_R_32F, 1, m->b_array,
		    CUDA_R_32F, 1, m->beta, m->c_array, CUDA_R_32F, 1,
		    BATCH_COUNT, CUBLAS_COMPUTE_32F, CUBLAS_GEMM_DEFAULT));
	case FORM_COUNT:
		break;
	}
	abort();
}

int
main(void)
{
	const float a[BATCH_COUNT] = { 1, 3 }, b[BATCH_COUNT] = { 4, 5 };
	const float alpha = 1, beta = 0;
	struct gemm_device device;
	struct gemm_matrices *m = &device.matrices;
	float result[BATCH_COUNT];

	open_gemm(&device, &alpha, &beta, a, b, sizeof(a[0]), CELL, false);
	for (enum gemm_form form = SINGLE; form <= FORM_COUNT; form++) {
		CHECK(cudaMemsetAsync(m->c, 0, sizeof(result), device.stream) == cudaSuccess);
		if (form == FORM_COUNT) {
			CHECK(cublasSgemm(device.handle, CUBLAS_OP_N, CUBLAS_OP_N, 1, 1, 1,
			    m->alpha, m->a, 1, m->b, 1, m->beta, m->c, 1) == CUBLAS_STATUS_SUCCESS);
		} else
			CHECK(run(device.handle, form, m) == CUBLAS_STATUS_SUCCESS);
		CHECK(cudaMemcpyAsync(result, m->c, sizeof(result), cudaMemcpyDeviceToHost,
		    device.stream) == cudaSuccess);
		CHECK(cudaStreamSynchronize(device.stream) == cudaSuccess);
		CHECK(result[0] == a[0] * b[0]);
		if (form == STRIDED || form == POINTERS)
			CHECK(result[1] == a[1] * b[1]);
	}
	close_gemm(&device);
	return (EXIT_SUCCESS);
}
