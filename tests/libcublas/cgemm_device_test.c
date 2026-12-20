/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>

#include "gemm_device_fixture.h"

#if defined(TEST_COMPLEX_DOUBLE)
typedef cuDoubleComplex element;
#define GEMM_SINGLE cublasZgemm
#define GEMM_STRIDED cublasZgemmStridedBatched
#define GEMM_POINTERS cublasZgemmBatched
/* A scalar perturbation that survives double but disappears in float. */
#define ALPHA_PERTURBATION 0x1p-40
#else
typedef cuComplex element;
#define GEMM_SINGLE cublasCgemm
#define GEMM_STRIDED cublasCgemmStridedBatched
#define GEMM_POINTERS cublasCgemmBatched
#define ALPHA_PERTURBATION 0.0
#endif

enum { STRIDE = CELL + 1 };

static cublasStatus_t
run(cublasHandle_t handle, enum gemm_form form, const struct gemm_matrices *p)
{
	switch (form) {
	case SINGLE:
		return (GEMM_SINGLE(handle, CUBLAS_OP_C, CUBLAS_OP_C, CELL,
		    CELL, CELL, p->alpha, p->a, CELL, p->b, CELL, p->beta,
		    p->c, CELL));
	case STRIDED:
		return (GEMM_STRIDED(handle, CUBLAS_OP_C,
		    CUBLAS_OP_C, CELL, CELL, CELL, p->alpha, p->a, CELL, STRIDE,
		    p->b, CELL, STRIDE, p->beta, p->c, CELL, STRIDE, BATCH_COUNT));
	case POINTERS:
		return (GEMM_POINTERS(handle, CUBLAS_OP_C, CUBLAS_OP_C,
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
	const element pad = {.x = -23.0f, .y = -11.0f};
	const element initial[BATCH_COUNT * STRIDE] = {
		{.x = 7.0f, .y = 11.0f}, pad, {.x = -2.0f, .y = 6.0f}, pad
	};
	/* The conjugated products before alpha are -7-22i and 10-10i.
	 * The pointer-array form submits them in reverse order. */
	const element strided[BATCH_COUNT] = {
		{.x = 26.0 - 7.0 * ALPHA_PERTURBATION,
		    .y = -47.0 - 22.0 * ALPHA_PERTURBATION},
		{.x = 34.0 + 10.0 * ALPHA_PERTURBATION,
		    .y = -2.0 - 10.0 * ALPHA_PERTURBATION}
	};
	const element pointers[BATCH_COUNT] = {
		{.x = 48.0 + 10.0 * ALPHA_PERTURBATION,
		    .y = -6.0 - 10.0 * ALPHA_PERTURBATION},
		{.x = 12.0 - 7.0 * ALPHA_PERTURBATION,
		    .y = -43.0 - 22.0 * ALPHA_PERTURBATION}
	};
	struct gemm_matrices invalid = *device;
	element out[BATCH_COUNT * STRIDE];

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
		const element want = computed ?
		    (form == POINTERS ? pointers[i] : strided[i]) :
		    initial[i * STRIDE];

		CHECK(out[i * STRIDE].x == want.x && out[i * STRIDE].y == want.y);
		CHECK(out[i * STRIDE + CELL].x == pad.x &&
		    out[i * STRIDE + CELL].y == pad.y);
	}
}

#if defined(TEST_COMPLEX_DOUBLE)
static void
test_device_refusals(const struct gemm_device *device)
{
	const struct gemm_matrices *m = &device->matrices;
	cudaStream_t closed;

	/* This column count is wider than one native grid permits. */
	CHECK(GEMM_SINGLE(device->handle, CUBLAS_OP_N, CUBLAS_OP_N, CELL,
	    INT_MAX, CELL, m->alpha, m->a, CELL, m->b, CELL, m->beta,
	    m->c, CELL) == CUBLAS_STATUS_NOT_SUPPORTED);

	CHECK(cudaStreamCreate(&closed) == cudaSuccess);
	CHECK(cudaStreamDestroy(closed) == cudaSuccess);
	CHECK(cublasSetStream(device->handle, closed) == CUBLAS_STATUS_SUCCESS);
	CHECK(run(device->handle, SINGLE, m) == CUBLAS_STATUS_EXECUTION_FAILED);
	(void)cudaGetLastError();
	CHECK(cublasSetStream(device->handle, device->stream) ==
	    CUBLAS_STATUS_SUCCESS);
}
#endif

int
main(int argc, char **argv)
{
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const element alpha = {.x = 2.0 + ALPHA_PERTURBATION, .y = 1.0};
	const element beta = {.x = 1.0f, .y = -1.0f};
	const element a[BATCH_COUNT * STRIDE] = {
		[0] = {.x = 2.0f, .y = 3.0f},
		[STRIDE] = {.x = 3.0f, .y = -1.0f}
	};
	const element b[BATCH_COUNT * STRIDE] = {
		[0] = {.x = 4.0f, .y = 5.0f},
		[STRIDE] = {.x = 2.0f, .y = 4.0f}
	};
	struct gemm_device device;

	open_gemm(&device, &alpha, &beta, a, b, sizeof(a[0]), STRIDE, true);

	for (enum gemm_form form = SINGLE; form < FORM_COUNT; form++)
		test_form(device.handle, device.stream, form, &device.matrices,
		    fake);

#if defined(TEST_COMPLEX_DOUBLE)
	if (fake)
		test_device_refusals(&device);
#endif
	close_gemm(&device);
	return (EXIT_SUCCESS);
}
