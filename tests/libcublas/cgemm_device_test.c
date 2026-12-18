/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "gemm_device_fixture.h"

enum { STRIDE = CELL + 1 };

static cublasStatus_t
run(cublasHandle_t handle, enum gemm_form form, const struct gemm_matrices *p)
{
	switch (form) {
	case SINGLE:
		return (cublasCgemm(handle, CUBLAS_OP_C, CUBLAS_OP_C, CELL,
		    CELL, CELL, p->alpha, p->a, CELL, p->b, CELL, p->beta,
		    p->c, CELL));
	case STRIDED:
		return (cublasCgemmStridedBatched(handle, CUBLAS_OP_C,
		    CUBLAS_OP_C, CELL, CELL, CELL, p->alpha, p->a, CELL, STRIDE,
		    p->b, CELL, STRIDE, p->beta, p->c, CELL, STRIDE, BATCH_COUNT));
	case POINTERS:
		return (cublasCgemmBatched(handle, CUBLAS_OP_C, CUBLAS_OP_C,
		    CELL, CELL, CELL, p->alpha, p->a_array, CELL, p->b_array,
		    CELL, p->beta, p->c_array, CELL, BATCH_COUNT));
	case FORM_COUNT:
		break;
	}
	abort();
}

static void
test_form(cublasHandle_t handle, cudaStream_t stream, enum gemm_form form,
    const struct gemm_matrices *device, bool fake)
{
	const cuComplex pad = {.x = -23.0f, .y = -11.0f};
	const cuComplex initial[BATCH_COUNT * STRIDE] = {
		{.x = 7.0f, .y = 11.0f}, pad, {.x = -2.0f, .y = 6.0f}, pad
	};
	/* The conjugated products before alpha are -7-22i and 10-10i.
	 * The pointer-array form submits them in reverse order. */
	const cuComplex strided[BATCH_COUNT] = {
		{.x = 26.0f, .y = -47.0f}, {.x = 34.0f, .y = -2.0f}
	};
	const cuComplex pointers[BATCH_COUNT] = {
		{.x = 48.0f, .y = -6.0f}, {.x = 12.0f, .y = -43.0f}
	};
	struct gemm_matrices invalid = *device;
	cuComplex out[BATCH_COUNT * STRIDE];

	CHECK(cudaMemcpyAsync(device->c, initial, sizeof(initial),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	invalid.alpha = NULL;
	CHECK(run(handle, form, &invalid) == CUBLAS_STATUS_INVALID_VALUE);
	invalid = *device;
	invalid.beta = NULL;
	CHECK(run(handle, form, &invalid) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(run(handle, form, device) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaMemcpyAsync(out, device->c, sizeof(out),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(stream) == cudaSuccess);
	for (size_t i = 0; i < BATCH_COUNT; i++) {
		const bool computed = !fake && (form != SINGLE || i == 0);
		const cuComplex want = computed ?
		    (form == POINTERS ? pointers[i] : strided[i]) :
		    initial[i * STRIDE];

		CHECK(out[i * STRIDE].x == want.x && out[i * STRIDE].y == want.y);
		CHECK(out[i * STRIDE + CELL].x == pad.x &&
		    out[i * STRIDE + CELL].y == pad.y);
	}
}

int
main(int argc, char **argv)
{
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const cuComplex alpha = {.x = 2.0f, .y = 1.0f};
	const cuComplex beta = {.x = 1.0f, .y = -1.0f};
	const cuComplex a[BATCH_COUNT * STRIDE] = {
		[0] = {.x = 2.0f, .y = 3.0f},
		[STRIDE] = {.x = 3.0f, .y = -1.0f}
	};
	const cuComplex b[BATCH_COUNT * STRIDE] = {
		[0] = {.x = 4.0f, .y = 5.0f},
		[STRIDE] = {.x = 2.0f, .y = 4.0f}
	};
	struct gemm_device device;

	open_gemm(&device, &alpha, &beta, a, b, sizeof(a[0]), STRIDE, true);

	for (enum gemm_form form = SINGLE; form < FORM_COUNT; form++)
		test_form(device.handle, device.stream, form, &device.matrices,
		    fake);

	close_gemm(&device);
	return (EXIT_SUCCESS);
}
