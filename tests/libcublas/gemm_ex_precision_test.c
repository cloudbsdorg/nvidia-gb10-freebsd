/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>

#include "gemm_device_fixture.h"

enum { STRIDE = CELL + 1 };

struct gemm_ex_case {
	cudaDataType_t dtype;
	cublasComputeType_t compute;
	cublasOperation_t op;
	const void *alpha, *beta, *a, *b, *expected;
	size_t bytes;
};

static cublasStatus_t
run(cublasHandle_t handle, enum gemm_form form, const struct gemm_ex_case *t,
    const struct gemm_matrices *m)
{
	switch (form) {
	case SINGLE:
		return (cublasGemmEx(handle, t->op, t->op, CELL, CELL, CELL,
		    m->alpha, m->a, t->dtype, CELL, m->b, t->dtype, CELL,
		    m->beta, m->c, t->dtype, CELL, t->compute,
		    CUBLAS_GEMM_DEFAULT));
	case STRIDED:
		return (cublasGemmStridedBatchedEx(handle, t->op, t->op, CELL,
		    CELL, CELL, m->alpha, m->a, t->dtype, CELL, STRIDE, m->b,
		    t->dtype, CELL, STRIDE, m->beta, m->c, t->dtype, CELL,
		    STRIDE, BATCH_COUNT, t->compute, CUBLAS_GEMM_DEFAULT));
	case POINTERS:
		return (cublasGemmBatchedEx(handle, t->op, t->op, CELL, CELL,
		    CELL, m->alpha, m->a_array, t->dtype, CELL, m->b_array,
		    t->dtype, CELL, m->beta, m->c_array, t->dtype, CELL,
		    BATCH_COUNT, t->compute, CUBLAS_GEMM_DEFAULT));
	case FORM_COUNT:
		break;
	}
	abort();
}

static void
check_invalid(cublasHandle_t handle, enum gemm_form form,
    const struct gemm_ex_case *t, const struct gemm_matrices *m)
{
	struct gemm_ex_case bad_type = *t;
	struct gemm_matrices bad_scale = *m;

	bad_type.compute = CUBLAS_COMPUTE_16F;
	CHECK(run(NULL, form, t, m) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(run(handle, form, &bad_type, m) == CUBLAS_STATUS_NOT_SUPPORTED);
	bad_scale.alpha = NULL;
	CHECK(run(handle, form, t, &bad_scale) == CUBLAS_STATUS_INVALID_VALUE);
	bad_scale = *m;
	bad_scale.beta = NULL;
	CHECK(run(handle, form, t, &bad_scale) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_large_matrix(cublasHandle_t handle, const struct gemm_ex_case *t,
    const struct gemm_matrices *m)
{
	const int oversized = INT_MAX;

	CHECK(cublasGemmEx(handle, CUBLAS_OP_N, CUBLAS_OP_N, oversized,
	    CELL, oversized, m->alpha, m->a, t->dtype, oversized, m->b,
	    t->dtype, oversized, m->beta, m->c, t->dtype, oversized,
	    t->compute, CUBLAS_GEMM_DEFAULT) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_cells(enum gemm_form form, const struct gemm_ex_case *t,
    const void *out, bool computed)
{
	const size_t step = STRIDE * t->bytes;
	const char *actual = out;
	const char *expected = t->expected;
	const unsigned char zero[sizeof(cuComplex)] = { 0 };

	for (size_t i = 0; i < BATCH_COUNT; i++) {
		const bool active = computed && (form != SINGLE || i == 0);
		const void *value = active ? expected + i * step :
		    (const void *)zero;

		CHECK(memcmp(actual + i * step, value, t->bytes) == 0);
		CHECK(memcmp(actual + i * step + t->bytes, zero,
		    t->bytes) == 0);
	}
}

static void
test_host(const struct gemm_ex_case *t)
{
	const size_t step = STRIDE * t->bytes;
	const size_t bytes = BATCH_COUNT * step;
	void *out = calloc(1, bytes);
	struct gemm_matrices m = {
		.alpha = (void *)t->alpha, .beta = (void *)t->beta,
		.a = (void *)t->a, .b = (void *)t->b, .c = out,
	};
	const void *a_array[] = { t->a, (const char *)t->a + step };
	const void *b_array[] = { t->b, (const char *)t->b + step };
	void *c_array[BATCH_COUNT];
	cublasHandle_t handle;

	CHECK(out != NULL);
	c_array[0] = out;
	c_array[1] = (char *)out + step;
	m.a_array = a_array;
	m.b_array = b_array;
	m.c_array = c_array;
	CHECK(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	for (enum gemm_form form = SINGLE; form < FORM_COUNT; form++) {
		memset(out, 0, bytes);
		CHECK(run(handle, form, t, &m) == CUBLAS_STATUS_SUCCESS);
		check_invalid(handle, form, t, &m);
		check_cells(form, t, out, true);
	}
	check_large_matrix(handle, t, &m);
	CHECK(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	free(out);
}

static void
test_device(const struct gemm_ex_case *t, bool fake)
{
	const size_t bytes = BATCH_COUNT * STRIDE * t->bytes;
	void *out = malloc(bytes);
	struct gemm_device device;

	CHECK(out != NULL);
	open_gemm(&device, t->alpha, t->beta, t->a, t->b, t->bytes, STRIDE,
	    false);
	for (enum gemm_form form = SINGLE; form < FORM_COUNT; form++) {
		CHECK(cudaMemsetAsync(device.matrices.c, 0, bytes, device.stream) ==
		    cudaSuccess);
		CHECK(run(device.handle, form, t, &device.matrices) ==
		    CUBLAS_STATUS_SUCCESS);
		check_invalid(device.handle, form, t, &device.matrices);
		CHECK(cudaMemcpyAsync(out, device.matrices.c, bytes,
		    cudaMemcpyDeviceToHost, device.stream) == cudaSuccess);
		CHECK(cudaStreamSynchronize(device.stream) == cudaSuccess);
		check_cells(form, t, out, !fake);
	}
	check_large_matrix(device.handle, t, &device.matrices);
	close_gemm(&device);
	free(out);
}

int
main(int argc, char **argv)
{
	const double dscale = 1.0 + 0x1p-40, dzero = 0.0;
	const double da[BATCH_COUNT * STRIDE] = { [0] = 4.0, [STRIDE] = 8.0 };
	const double db[BATCH_COUNT * STRIDE] = { [0] = 2.0, [STRIDE] = 3.0 };
	const double dc[BATCH_COUNT * STRIDE] = {
		[0] = dscale * da[0] * db[0],
		[STRIDE] = dscale * da[STRIDE] * db[STRIDE]
	};
	const cuComplex cscale = { .x = 1.0f, .y = -1.0f }, czero = { 0 };
	const cuComplex ca[BATCH_COUNT * STRIDE] = {
		[0] = { .x = 1.0f, .y = 2.0f }, [STRIDE] = { .x = 3.0f, .y = 1.0f }
	};
	const cuComplex cb[BATCH_COUNT * STRIDE] = {
		[0] = { .x = 3.0f, .y = 4.0f }, [STRIDE] = { .x = 2.0f }
	};
	/* Conjugate both inputs before multiplying by the complex scale. */
	const cuComplex cc[BATCH_COUNT * STRIDE] = {
		[0] = { .x = -15.0f, .y = -5.0f },
		[STRIDE] = { .x = 4.0f, .y = -8.0f }
	};
	struct gemm_ex_case t;

	CHECK(argc == 3);
	if (strcmp(argv[1], "double") == 0)
		t = (struct gemm_ex_case){
			.dtype = CUDA_R_64F, .compute = CUBLAS_COMPUTE_64F,
			.op = CUBLAS_OP_N, .alpha = &dscale, .beta = &dzero,
			.a = da, .b = db, .expected = dc, .bytes = sizeof(da[0]),
		};
	else {
		CHECK(strcmp(argv[1], "complex") == 0);
		t = (struct gemm_ex_case){
			.dtype = CUDA_C_32F, .compute = CUBLAS_COMPUTE_32F,
			.op = CUBLAS_OP_C, .alpha = &cscale, .beta = &czero,
			.a = ca, .b = cb, .expected = cc, .bytes = sizeof(ca[0]),
		};
	}
	if (strcmp(argv[2], "host") == 0)
		test_host(&t);
	else
		test_device(&t, strcmp(argv[2], "fake") == 0);
	return (EXIT_SUCCESS);
}
