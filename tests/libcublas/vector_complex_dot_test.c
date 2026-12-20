/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <float.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <cublas_v2.h>
#ifdef VECTOR_DOT_DEVICE
#include "vector_dot_device_fixture.h"
#endif

#ifdef VECTOR_TEST_DOUBLE
typedef cuDoubleComplex complex_value;
#define DOTU cublasZdotu
#define DOTC cublasZdotc
#define REAL_EPSILON DBL_EPSILON
#else
typedef cuComplex complex_value;
#define DOTU cublasCdotu
#define DOTC cublasCdotc
#define REAL_EPSILON FLT_EPSILON
#endif

enum { COUNT = 2, STRIDE = 2, SPAN = (COUNT - 1) * STRIDE + 1 };
enum case_id { FORWARD, REVERSE_X, REVERSE_Y, PRECISE, EMPTY, CASE_COUNT };

typedef cublasStatus_t (*dot_fn)(cublasHandle_t, int, const complex_value *,
    int, const complex_value *, int, complex_value *);

static const struct dot_variant {
	dot_fn call;
	complex_value expected[CASE_COUNT];
} variants[] = {
	{ .call = DOTU, .expected = {
	    [FORWARD] = { .x = 6, .y = 7 },
	    [REVERSE_X] = { .x = -11, .y = 13 },
	    [REVERSE_Y] = { .x = -11, .y = 13 },
	    [PRECISE] = { .x = 1 + REAL_EPSILON, .y = -REAL_EPSILON },
	} },
	{ .call = DOTC, .expected = {
	    [FORWARD] = { .x = 2, .y = 19 },
	    [REVERSE_X] = { .x = 3, .y = 1 },
	    [REVERSE_Y] = { .x = 3, .y = 1 },
	    [PRECISE] = { .x = 1 + REAL_EPSILON, .y = REAL_EPSILON },
	} }
};

static const complex_value sentinel = { .x = -999, .y = 999 };

struct fixture {
	complex_value x[SPAN], y[SPAN], unit, precise;
	complex_value out[CASE_COUNT];
};

static struct fixture
make_fixture(void)
{
	struct fixture data = {
		.x = { [0] = { .x = 1, .y = 2 }, [1] = sentinel,
		    [STRIDE] = { .x = 3, .y = -1 } },
		.y = { [0] = { .x = -2, .y = 1 }, [1] = sentinel,
		    [STRIDE] = { .x = 2, .y = 4 } },
		.unit = { .x = 1 },
		.precise = { .x = 1 + REAL_EPSILON, .y = -REAL_EPSILON }
	};

	for (enum case_id i = FORWARD; i < CASE_COUNT; i++)
		data.out[i] = sentinel;
	return (data);
}

static void
check_value(complex_value value, complex_value expected)
{
	assert(value.x == expected.x && value.y == expected.y);
}

static void
check_invalid(dot_fn dot, cublasHandle_t h, struct fixture *data)
{
	const complex_value *x = data->x, *y = data->y;
	complex_value *out = data->out;
	const void *last_address = (const void *)(uintptr_t)UINTPTR_MAX;

	assert(dot(NULL, COUNT, x, STRIDE, y, STRIDE, out) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(dot(h, COUNT, x, STRIDE, y, STRIDE, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot(h, COUNT, NULL, STRIDE, y, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot(h, COUNT, x, STRIDE, NULL, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot(h, COUNT, x, 0, y, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot(h, COUNT, x, STRIDE, y, 0, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot(h, INT_MAX, x, INT_MIN, y, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot(h, INT_MAX, x, STRIDE, y, INT_MIN, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot(h, 1, last_address, STRIDE, y, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot(h, 1, x, STRIDE, last_address, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
}

static void
run_cases(dot_fn dot, cublasHandle_t h, const struct fixture *data,
    complex_value *out)
{
	const complex_value *x = data->x, *y = data->y;

	assert(dot(h, COUNT, x, STRIDE, y, STRIDE, &out[FORWARD]) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(dot(h, COUNT, x, -STRIDE, y, STRIDE, &out[REVERSE_X]) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(dot(h, COUNT, x, STRIDE, y, -STRIDE, &out[REVERSE_Y]) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(dot(h, 1, &data->precise, INT_MIN, &data->unit, INT_MAX,
	    &out[PRECISE]) == CUBLAS_STATUS_SUCCESS);
	assert(dot(h, 0, NULL, 0, NULL, 0, &out[EMPTY]) == CUBLAS_STATUS_SUCCESS);
}

static void
verify(const struct dot_variant *test, const complex_value *out, bool untouched)
{
	for (enum case_id i = FORWARD; i < CASE_COUNT; i++)
		check_value(out[i], untouched ? sentinel : test->expected[i]);
}

#ifdef VECTOR_DOT_DEVICE
static void
check_launch_error(dot_fn dot, cublasHandle_t h, struct fixture *device)
{
	cudaStream_t destroyed;

	assert(cudaStreamCreate(&destroyed) == cudaSuccess);
	assert(cublasSetStream(h, destroyed) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(destroyed) == cudaSuccess);
	assert(cublasSetPointerMode(h, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(dot(h, COUNT, device->x, STRIDE, device->y, STRIDE,
	    device->out) == CUBLAS_STATUS_EXECUTION_FAILED);

	complex_value out = sentinel;

	assert(cublasSetPointerMode(h, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(dot(h, COUNT, device->x, STRIDE, device->y, STRIDE, &out) ==
	    CUBLAS_STATUS_EXECUTION_FAILED);
	check_value(out, sentinel);
}

static void
run_device(cublasHandle_t h, const struct fixture *initial,
    const struct dot_variant *test, bool fake, bool invalid_only)
{
	cudaStream_t stream;
	struct fixture *device = open_dot_device(h, &stream, initial,
	    sizeof(*initial));
	complex_value out[CASE_COUNT];

	check_invalid(test->call, h, device);
	if (!invalid_only)
		run_cases(test->call, h, device, device->out);
	read_dot_results(stream, out, device->out, sizeof(out));
	verify(test, out, fake || invalid_only);

	if (!invalid_only) {
		assert(cublasSetPointerMode(h, CUBLAS_POINTER_MODE_HOST) ==
		    CUBLAS_STATUS_SUCCESS);
		run_cases(test->call, h, device, out);
		if (fake)
			check_value(out[EMPTY], test->expected[EMPTY]);
		else
			verify(test, out, false);
		check_launch_error(test->call, h, device);
	}
	assert(cudaFree(device) == cudaSuccess);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
}
#else
static void
run_host(cublasHandle_t h, const struct dot_variant *test)
{
	struct fixture data = make_fixture();

	check_invalid(test->call, h, &data);
	verify(test, data.out, true);
	assert(cublasSetPointerMode(h, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(test->call(h, COUNT, data.x, STRIDE, data.y, STRIDE, data.out) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	verify(test, data.out, true);
	assert(cublasSetPointerMode(h, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	run_cases(test->call, h, &data, data.out);
	verify(test, data.out, false);
}
#endif

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	const size_t count = sizeof(variants) / sizeof(variants[0]);

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
#ifdef VECTOR_DOT_DEVICE
	const bool invalid_only = argc > 1 && strcmp(argv[1], "invalid") == 0;
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	const struct fixture initial = make_fixture();

	for (size_t i = 0; i < count; i++)
		run_device(handle, &initial, &variants[i], fake, invalid_only);
#else
	(void)argc;
	(void)argv;
	for (size_t i = 0; i < count; i++)
		run_host(handle, &variants[i]);
#endif
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (0);
}
