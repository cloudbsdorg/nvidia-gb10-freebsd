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
		return (cublasDgemm(handle, CUBLAS_OP_N, CUBLAS_OP_N, 1, 1, 1,
		    m->alpha, m->a, 1, m->b, 1, m->beta, m->c, 1));
	case STRIDED:
		return (cublasDgemmStridedBatched(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    1, 1, 1, m->alpha, m->a, 1, 1, m->b, 1, 1, m->beta,
		    m->c, 1, 1, BATCH_COUNT));
	case POINTERS:
		return (cublasDgemmBatched(handle, CUBLAS_OP_N, CUBLAS_OP_N,
		    1, 1, 1, m->alpha, m->a_array, 1, m->b_array, 1, m->beta,
		    m->c_array, 1, BATCH_COUNT));
	case FORM_COUNT:
		break;
	}
	abort();
}

int
main(int argc, char **argv)
{
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const double host_a[BATCH_COUNT] = { 1.0 + 0x1p-40, 3.0 };
	const double host_b[BATCH_COUNT] = { 4.0, 5.0 };
	const double initial[BATCH_COUNT] = { -7.0, -11.0 };
	/* Both factors lose bits if device pointer mode narrows them. */
	const double alpha = 2.0 + 0x1p-40, beta = 1.0 + 0x1p-42;
	double result[BATCH_COUNT];
	struct gemm_device device;

	open_gemm(&device, &alpha, &beta, host_a, host_b, sizeof(host_a[0]),
	    CELL, false);

	for (enum gemm_form form = SINGLE; form < FORM_COUNT; form++) {
		struct gemm_matrices invalid = device.matrices;

		CHECK(cudaMemcpyAsync(device.matrices.c, initial, sizeof(initial),
		    cudaMemcpyHostToDevice, device.stream) == cudaSuccess);
		invalid.alpha = NULL;
		CHECK(run(device.handle, form, &invalid) ==
		    CUBLAS_STATUS_INVALID_VALUE);
		CHECK(run(device.handle, form, &device.matrices) ==
		    CUBLAS_STATUS_SUCCESS);
		CHECK(cudaMemcpyAsync(result, device.matrices.c, sizeof(result),
		    cudaMemcpyDeviceToHost, device.stream) == cudaSuccess);
		CHECK(cudaStreamSynchronize(device.stream) == cudaSuccess);
		for (size_t batch = 0; batch < BATCH_COUNT; batch++) {
			const bool computed = !fake && (form != SINGLE || batch == 0);
			const double expected = computed ?
			    alpha * (host_a[batch] * host_b[batch]) +
			    beta * initial[batch] : initial[batch];

			CHECK(result[batch] == expected);
		}
	}

	close_gemm(&device);
	return (EXIT_SUCCESS);
}
