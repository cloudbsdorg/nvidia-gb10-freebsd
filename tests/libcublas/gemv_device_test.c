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
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,           \
		    #condition);                                          \
		exit(EXIT_FAILURE);                                        \
	}                                                                 \
} while (0)

struct fixture {
	cublasHandle_t handle;
	cudaStream_t stream;
	bool fake;
};

/* One scalar/output cell isolates each entry's device scalar and data ABI. */
enum { CELL_COUNT = 1, UNIT_INCREMENT = 1 };

static void *
upload(const struct fixture *fixture, const void *data, size_t size)
{
	void *device;

	CHECK(cudaMalloc(&device, size) == cudaSuccess);
	CHECK(cudaMemcpyAsync(device, data, size, cudaMemcpyHostToDevice,
	    fixture->stream) == cudaSuccess);
	return (device);
}

static void
download(const struct fixture *fixture, void *data, const void *device,
    size_t size)
{
	CHECK(cudaMemcpyAsync(data, device, size, cudaMemcpyDeviceToHost,
	    fixture->stream) == cudaSuccess);
	CHECK(cudaStreamSynchronize(fixture->stream) == cudaSuccess);
}

#ifndef GEMV_TEST_BATCH
static void
select_closed_stream(const struct fixture *fixture)
{
	cudaStream_t closed_stream;

	CHECK(cudaStreamCreate(&closed_stream) == cudaSuccess);
	CHECK(cudaStreamDestroy(closed_stream) == cudaSuccess);
	CHECK(cublasSetStream(fixture->handle, closed_stream) ==
	    CUBLAS_STATUS_SUCCESS);
}

static void
restore_stream(const struct fixture *fixture)
{
	(void)cudaGetLastError();
	CHECK(cublasSetStream(fixture->handle, fixture->stream) ==
	    CUBLAS_STATUS_SUCCESS);
}

#ifndef GEMV_TEST_COMPLEX_DOUBLE
static void
test_single(const struct fixture *fixture)
{
	const float alpha = 2.0f, beta = 3.0f;
	const float a = 4.0f, x = 5.0f, initial = 6.0f;
	const float expected = alpha * a * x + beta * initial;
	const float *da = upload(fixture, &alpha, sizeof(alpha));
	const float *db = upload(fixture, &beta, sizeof(beta));
	const float *dm = upload(fixture, &a, sizeof(a));
	const float *dx = upload(fixture, &x, sizeof(x));
	float *dy = upload(fixture, &initial, sizeof(initial));
	float actual;

	CHECK(cublasSgemv(fixture->handle, CUBLAS_OP_N, CELL_COUNT, CELL_COUNT,
	    da, dm, CELL_COUNT, dx, UNIT_INCREMENT, NULL, dy, UNIT_INCREMENT) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	if (fixture->fake)
		CHECK(cudaGetDevice(NULL) == cudaErrorInvalidValue);
	CHECK(cublasSgemv(fixture->handle, CUBLAS_OP_N, CELL_COUNT, CELL_COUNT,
	    da, dm, CELL_COUNT, dx, UNIT_INCREMENT, db, dy, UNIT_INCREMENT) ==
	    CUBLAS_STATUS_SUCCESS);
	if (fixture->fake)
		CHECK(cudaGetLastError() == cudaErrorInvalidValue);
	download(fixture, &actual, dy, sizeof(actual));
	CHECK(actual == (fixture->fake ? initial : expected));

	if (fixture->fake) {
		select_closed_stream(fixture);
		CHECK(cublasSgemv(fixture->handle, CUBLAS_OP_N, CELL_COUNT,
		    CELL_COUNT, da, dm, CELL_COUNT, dx, UNIT_INCREMENT, db,
		    dy, UNIT_INCREMENT) == CUBLAS_STATUS_EXECUTION_FAILED);
		restore_stream(fixture);
		download(fixture, &actual, dy, sizeof(actual));
		CHECK(actual == initial);
	}
	CHECK(cudaFree(dy) == cudaSuccess);
	CHECK(cudaFree((void *)dx) == cudaSuccess);
	CHECK(cudaFree((void *)dm) == cudaSuccess);
	CHECK(cudaFree((void *)db) == cudaSuccess);
	CHECK(cudaFree((void *)da) == cudaSuccess);
}

static void
test_double(const struct fixture *fixture)
{
	const double alpha = 0x1.000000001p0, beta = 0.0;
	const double a = 2.0, x = 3.0, initial = 4.0;
	const double expected = alpha * a * x;
	const double *da = upload(fixture, &alpha, sizeof(alpha));
	const double *db = upload(fixture, &beta, sizeof(beta));
	const double *dm = upload(fixture, &a, sizeof(a));
	const double *dx = upload(fixture, &x, sizeof(x));
	double *dy = upload(fixture, &initial, sizeof(initial));
	double actual;

	CHECK(cublasDgemv(fixture->handle, CUBLAS_OP_T, CELL_COUNT, CELL_COUNT,
	    da, dm, CELL_COUNT, dx, UNIT_INCREMENT, db, dy, UNIT_INCREMENT) ==
	    CUBLAS_STATUS_SUCCESS);
	download(fixture, &actual, dy, sizeof(actual));
	CHECK(actual == (fixture->fake ? initial : expected));
	CHECK(cudaFree(dy) == cudaSuccess);
	CHECK(cudaFree((void *)dx) == cudaSuccess);
	CHECK(cudaFree((void *)dm) == cudaSuccess);
	CHECK(cudaFree((void *)db) == cudaSuccess);
	CHECK(cudaFree((void *)da) == cudaSuccess);
}

#endif

#ifdef GEMV_TEST_COMPLEX_DOUBLE
typedef cuDoubleComplex complex_element;
#define GEMV_COMPLEX cublasZgemv
#define GEMV_PERTURBATION 0x1p-40
#else
typedef cuComplex complex_element;
#define GEMV_COMPLEX cublasCgemv
#define GEMV_PERTURBATION 0.0
#endif

static void
test_complex(const struct fixture *fixture)
{
	const complex_element alpha = {.x = 0, .y = 1}, beta = {.x = 1, .y = 1};
	const complex_element a = {.x = 1.0 + GEMV_PERTURBATION, .y = 2};
	const complex_element x = {.x = 1, .y = 1};
	const complex_element initial = {.x = 2, .y = 1};
	const complex_element expected = {
		.x = 2.0 - GEMV_PERTURBATION, .y = 6.0 + GEMV_PERTURBATION
	};
	const complex_element *da = upload(fixture, &alpha, sizeof(alpha));
	const complex_element *db = upload(fixture, &beta, sizeof(beta));
	const complex_element *dm = upload(fixture, &a, sizeof(a));
	const complex_element *dx = upload(fixture, &x, sizeof(x));
	complex_element *dy = upload(fixture, &initial, sizeof(initial));
	const complex_element want = fixture->fake ? initial : expected;
	complex_element actual;

	CHECK(GEMV_COMPLEX(fixture->handle, CUBLAS_OP_C, CELL_COUNT, CELL_COUNT,
	    da, dm, CELL_COUNT, dx, UNIT_INCREMENT, NULL, dy, UNIT_INCREMENT) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEMV_COMPLEX(fixture->handle, CUBLAS_OP_C, CELL_COUNT, CELL_COUNT,
	    da, dm, CELL_COUNT, dx, UNIT_INCREMENT, db, dy, UNIT_INCREMENT) ==
	    CUBLAS_STATUS_SUCCESS);
	download(fixture, &actual, dy, sizeof(actual));
	CHECK(actual.x == want.x && actual.y == want.y);
#ifdef GEMV_TEST_COMPLEX_DOUBLE
	if (fixture->fake) {
		select_closed_stream(fixture);
		CHECK(GEMV_COMPLEX(fixture->handle, CUBLAS_OP_C, CELL_COUNT,
		    CELL_COUNT, da, dm, CELL_COUNT, dx, UNIT_INCREMENT, db,
		    dy, UNIT_INCREMENT) == CUBLAS_STATUS_EXECUTION_FAILED);
		restore_stream(fixture);
	}
#endif
	CHECK(cudaFree(dy) == cudaSuccess);
	CHECK(cudaFree((void *)dx) == cudaSuccess);
	CHECK(cudaFree((void *)dm) == cudaSuccess);
	CHECK(cudaFree((void *)db) == cudaSuccess);
	CHECK(cudaFree((void *)da) == cudaSuccess);
}
#else
static const float batch_alpha = 2.0f;
static const float batch_beta = 3.0f;

static void
test_split(const struct fixture *fixture, const float *alpha, const float *beta)
{
	/* The driver permits at most 65,535 blocks in grid dimension z. */
	enum { BATCH_GRID_LIMIT = 65535, SPLIT_MEMBERS = BATCH_GRID_LIMIT + 1 };
	const float initial = 2.0f;
	const float want = fixture->fake ? initial :
	    batch_alpha * initial * initial + batch_beta * initial;
	const size_t bytes = SPLIT_MEMBERS * sizeof(float);
	float *host = malloc(bytes);
	float *a, *x, *y;

	CHECK(host != NULL);
	for (size_t i = 0; i < SPLIT_MEMBERS; i++)
		host[i] = initial;
	a = upload(fixture, host, bytes);
	x = upload(fixture, host, bytes);
	y = upload(fixture, host, bytes);
	if (fixture->fake)
		CHECK(cudaGetDevice(NULL) == cudaErrorInvalidValue);
	CHECK(cublasSgemvStridedBatched(fixture->handle, CUBLAS_OP_N, CELL_COUNT,
	    CELL_COUNT, alpha, a, CELL_COUNT, CELL_COUNT, x, UNIT_INCREMENT,
	    CELL_COUNT, beta, y, UNIT_INCREMENT, CELL_COUNT, SPLIT_MEMBERS) ==
	    CUBLAS_STATUS_SUCCESS);
	if (fixture->fake)
		CHECK(cudaGetLastError() == cudaErrorInvalidValue);
	download(fixture, host, y, bytes);
	for (size_t i = 0; i < SPLIT_MEMBERS; i++)
		CHECK(host[i] == want);
	CHECK(cudaFree(y) == cudaSuccess);
	CHECK(cudaFree(x) == cudaSuccess);
	CHECK(cudaFree(a) == cudaSuccess);
	free(host);
}

static void
test_batch(const struct fixture *fixture)
{
	/* Each member occupies two elements, one result and one padding cell. */
	enum { MEMBERS = 2, STRIDE = 2 };
	const float pad = -9.0f;
	const float a[MEMBERS * STRIDE] = {4, pad, 5, pad};
	const float x[MEMBERS * STRIDE] = {3, pad, 4, pad};
	const float initial[MEMBERS * STRIDE] = {1, pad, 2, pad};
	const float once[MEMBERS * STRIDE] = {27, pad, 46, pad};
	const float twice[MEMBERS * STRIDE] = {105, pad, 178, pad};
	const float *da = upload(fixture, &batch_alpha, sizeof(batch_alpha));
	const float *db = upload(fixture, &batch_beta, sizeof(batch_beta));
	const float *dm = upload(fixture, a, sizeof(a));
	const float *dx = upload(fixture, x, sizeof(x));
	float *dy = upload(fixture, initial, sizeof(initial));
	const float *matrix[MEMBERS] = {dm, dm + STRIDE};
	const float *input[MEMBERS] = {dx, dx + STRIDE};
	float *output[MEMBERS] = {dy, dy + STRIDE};
	const float *const *device_matrix = upload(fixture, matrix, sizeof(matrix));
	const float *const *device_input = upload(fixture, input, sizeof(input));
	float *const *device_output = upload(fixture, output, sizeof(output));
	float actual[MEMBERS * STRIDE];

	CHECK(cublasSgemvBatched(fixture->handle, CUBLAS_OP_N, CELL_COUNT,
	    CELL_COUNT, da, device_matrix, CELL_COUNT, NULL, UNIT_INCREMENT,
	    db, device_output, UNIT_INCREMENT, MEMBERS) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasSgemvBatched(fixture->handle, CUBLAS_OP_N, CELL_COUNT,
	    CELL_COUNT, da, device_matrix, CELL_COUNT, device_input,
	    UNIT_INCREMENT, db, device_output, UNIT_INCREMENT, MEMBERS) ==
	    CUBLAS_STATUS_SUCCESS);
	download(fixture, actual, dy, sizeof(actual));
	CHECK(memcmp(actual, fixture->fake ? initial : once, sizeof(actual)) == 0);

	CHECK(cublasSgemvStridedBatched(fixture->handle, CUBLAS_OP_N, CELL_COUNT,
	    CELL_COUNT, da, dm, CELL_COUNT, STRIDE, dx, UNIT_INCREMENT, STRIDE,
	    db, dy, UNIT_INCREMENT, 0, MEMBERS) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasSgemvStridedBatched(fixture->handle, CUBLAS_OP_N, CELL_COUNT,
	    CELL_COUNT, da, dm + STRIDE, CELL_COUNT, -STRIDE, dx + STRIDE,
	    UNIT_INCREMENT, -STRIDE, db, dy + STRIDE, UNIT_INCREMENT, -STRIDE,
	    MEMBERS) == CUBLAS_STATUS_SUCCESS);
	download(fixture, actual, dy, sizeof(actual));
	CHECK(memcmp(actual, fixture->fake ? initial : twice, sizeof(actual)) == 0);

	test_split(fixture, da, db);
	CHECK(cudaFree((void *)device_output) == cudaSuccess);
	CHECK(cudaFree((void *)device_input) == cudaSuccess);
	CHECK(cudaFree((void *)device_matrix) == cudaSuccess);
	CHECK(cudaFree(dy) == cudaSuccess);
	CHECK(cudaFree((void *)dx) == cudaSuccess);
	CHECK(cudaFree((void *)dm) == cudaSuccess);
	CHECK(cudaFree((void *)db) == cudaSuccess);
	CHECK(cudaFree((void *)da) == cudaSuccess);
}
#endif

int
main(int argc, char **argv)
{
	struct fixture fixture = {.fake = argc > 1 && strcmp(argv[1], "fake") == 0};

	CHECK(cudaStreamCreate(&fixture.stream) == cudaSuccess);
	CHECK(cublasCreate(&fixture.handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetStream(fixture.handle, fixture.stream) == CUBLAS_STATUS_SUCCESS);
	CHECK(cublasSetPointerMode(fixture.handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
#ifndef GEMV_TEST_BATCH
#ifndef GEMV_TEST_COMPLEX_DOUBLE
	test_single(&fixture);
	test_double(&fixture);
#endif
	test_complex(&fixture);
#else
	test_batch(&fixture);
#endif
	CHECK(cublasDestroy(fixture.handle) == CUBLAS_STATUS_SUCCESS);
	CHECK(cudaStreamDestroy(fixture.stream) == cudaSuccess);
	return (EXIT_SUCCESS);
}
