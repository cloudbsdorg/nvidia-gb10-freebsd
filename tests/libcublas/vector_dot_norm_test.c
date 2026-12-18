/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>

#include <cublas_v2.h>
#ifdef VECTOR_DOT_DEVICE
#include <cuda_runtime_api.h>
#endif

#ifdef VECTOR_TEST_DOUBLE
typedef double real;
#define DOT cublasDdot
#define NORM cublasDnrm2
#define REAL_EPSILON DBL_EPSILON
#define REAL_MINIMUM DBL_MIN
#define REAL_MAXIMUM DBL_MAX
#else
typedef float real;
#define DOT cublasSdot
#define NORM cublasSnrm2
#define REAL_EPSILON FLT_EPSILON
#define REAL_MINIMUM FLT_MIN
#define REAL_MAXIMUM FLT_MAX
#endif

enum { COUNT = 3, STRIDE = 2, SPAN = (COUNT - 1) * STRIDE + 1 };
enum result_at {
	DOT_REVERSE_X, DOT_REVERSE_Y, DOT_REVERSE_BOTH, DOT_PRECISION,
	NORM_NORMAL, NORM_TINY, NORM_LARGE, DOT_EMPTY, NORM_EMPTY, RESULT_COUNT
};
enum {
	LEG_SHORT = 3,
	LEG_LONG = 4,
	HYPOTENUSE = 5,
	MAX_SCALE_HEADROOM = 8,
	NEGATIVE_COUNT = -1
};
static const real sentinel = -999;
static const real norm_scales[] = { 1, REAL_MINIMUM, REAL_MAXIMUM / MAX_SCALE_HEADROOM };

struct fixture {
	real x[SPAN], y[SPAN];
	real norm[NORM_LARGE - NORM_NORMAL + 1][SPAN];
	real precise, one;
	real output[RESULT_COUNT];
};

static struct fixture
make_fixture(void)
{
	struct fixture data = {
		.x = { -1, sentinel, 2, sentinel, -4 },
		.y = { 1, sentinel, 4, sentinel, 5 },
		.precise = 1 + REAL_EPSILON,
		.one = 1
	};

	for (size_t i = 0; i < sizeof(norm_scales) / sizeof(norm_scales[0]); i++) {
		data.norm[i][0] = LEG_SHORT * norm_scales[i];
		data.norm[i][1] = sentinel;
		data.norm[i][STRIDE] = -LEG_LONG * norm_scales[i];
		data.norm[i][STRIDE + 1] = sentinel;
	}
	for (size_t i = 0; i < RESULT_COUNT; i++)
		data.output[i] = sentinel;
	return (data);
}

static void
check_invalid(cublasHandle_t h, const struct fixture *args, real *out)
{
	assert(DOT(NULL, COUNT, args->x, STRIDE, args->y, STRIDE, out) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(NORM(NULL, COUNT, args->x, STRIDE, out) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(DOT(h, COUNT, args->x, STRIDE, args->y, STRIDE, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(NORM(h, COUNT, args->x, STRIDE, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(DOT(h, COUNT, NULL, STRIDE, args->y, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(DOT(h, COUNT, args->x, STRIDE, NULL, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(NORM(h, COUNT, NULL, STRIDE, out) == CUBLAS_STATUS_INVALID_VALUE);
	assert(DOT(h, COUNT, args->x, 0, args->y, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(DOT(h, COUNT, args->x, STRIDE, args->y, 0, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(DOT(h, INT_MAX, args->x, INT_MIN, args->y, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(DOT(h, INT_MAX, args->x, STRIDE, args->y, INT_MIN, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(NORM(h, INT_MAX, args->x, INT_MAX, out) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
run_cases(cublasHandle_t h, const struct fixture *args, real *out)
{
	assert(DOT(h, COUNT, args->x, -STRIDE, args->y, STRIDE,
	    &out[DOT_REVERSE_X]) == CUBLAS_STATUS_SUCCESS);
	assert(DOT(h, COUNT, args->x, STRIDE, args->y, -STRIDE,
	    &out[DOT_REVERSE_Y]) == CUBLAS_STATUS_SUCCESS);
	assert(DOT(h, COUNT, args->x, -STRIDE, args->y, -STRIDE,
	    &out[DOT_REVERSE_BOTH]) == CUBLAS_STATUS_SUCCESS);
	assert(DOT(h, 1, &args->precise, INT_MIN, &args->one, INT_MAX,
	    &out[DOT_PRECISION]) == CUBLAS_STATUS_SUCCESS);
	for (size_t i = NORM_NORMAL; i <= NORM_LARGE; i++)
		assert(NORM(h, COUNT, args->norm[i - NORM_NORMAL], STRIDE, &out[i]) ==
		    CUBLAS_STATUS_SUCCESS);
	assert(DOT(h, NEGATIVE_COUNT, NULL, -STRIDE, NULL, -STRIDE,
	    &out[DOT_EMPTY]) == CUBLAS_STATUS_SUCCESS);
	assert(NORM(h, COUNT, NULL, -STRIDE, &out[NORM_EMPTY]) == CUBLAS_STATUS_SUCCESS);
}

static void
verify_values(const real out[RESULT_COUNT])
{
	const real reversed = -1, both_reversed = -13;
	const real tolerance = 8 * REAL_EPSILON;

	assert(out[DOT_REVERSE_X] == reversed);
	assert(out[DOT_REVERSE_Y] == reversed);
	assert(out[DOT_REVERSE_BOTH] == both_reversed);
	assert(out[DOT_PRECISION] == 1 + REAL_EPSILON);
	for (size_t i = NORM_NORMAL; i <= NORM_LARGE; i++) {
		const real scale = norm_scales[i - NORM_NORMAL];

		assert(isfinite(out[i]));
		assert(fabs((double)(out[i] / scale - HYPOTENUSE)) <= tolerance);
	}
	assert(out[DOT_EMPTY] == 0);
	assert(out[NORM_EMPTY] == 0);
}

static void
verify_untouched(const real out[RESULT_COUNT])
{
	for (size_t i = 0; i < RESULT_COUNT; i++)
		assert(out[i] == sentinel);
}

#ifdef VECTOR_DOT_DEVICE
static void
run_device(cublasHandle_t h, const struct fixture *initial, bool fake,
    bool invalid_only)
{
	cudaStream_t stream;
	void *memory;
	real readback[RESULT_COUNT];

	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasSetStream(h, stream) == CUBLAS_STATUS_SUCCESS);
	assert(cudaMalloc(&memory, sizeof(*initial)) == cudaSuccess);
	struct fixture *device = memory;

	assert(cudaMemcpyAsync(device, initial, sizeof(*initial),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cublasSetPointerMode(h,
	    CUBLAS_POINTER_MODE_DEVICE) == CUBLAS_STATUS_SUCCESS);
	check_invalid(h, device, device->output);
	if (!invalid_only)
		run_cases(h, device, device->output);
	assert(cudaMemcpyAsync(readback, device->output, sizeof(readback),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	if (fake || invalid_only)
		verify_untouched(readback);
	else
		verify_values(readback);

	if (!invalid_only) {
		assert(cublasSetPointerMode(h,
		    CUBLAS_POINTER_MODE_HOST) == CUBLAS_STATUS_SUCCESS);
		run_cases(h, device, readback);
		if (fake) {
			assert(readback[DOT_EMPTY] == 0);
			assert(readback[NORM_EMPTY] == 0);
		} else {
			verify_values(readback);
		}
	}
	assert(cudaFree(device) == cudaSuccess);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
}
#else
static void
check_nonfinite(cublasHandle_t h)
{
	const real infinities[] = { INFINITY, -INFINITY };
	const real not_numbers[] = { 1, NAN };
	const real zero[] = { -0.0, 0.0 };
	const int count = sizeof(zero) / sizeof(zero[0]);
	real out;

	assert(NORM(h, count, infinities, 1, &out) == CUBLAS_STATUS_SUCCESS);
	assert(isinf(out) && out > 0);
	assert(NORM(h, count, not_numbers, 1, &out) == CUBLAS_STATUS_SUCCESS);
	assert(isnan(out));
	assert(NORM(h, count, zero, 1, &out) == CUBLAS_STATUS_SUCCESS);
	assert(out == 0 && !signbit(out));
	assert(NORM(h, count, NULL, 0, &out) == CUBLAS_STATUS_SUCCESS);
	assert(out == 0);
}
#endif

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	struct fixture data = make_fixture();

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
#ifdef VECTOR_DOT_DEVICE
	const bool invalid_only = argc > 1 && strcmp(argv[1], "invalid") == 0;
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;

	run_device(handle, &data, fake, invalid_only);
#else
	(void)argc;
	(void)argv;
	check_invalid(handle, &data, data.output);
	verify_untouched(data.output);
	run_cases(handle, &data, data.output);
	verify_values(data.output);
	check_nonfinite(handle);
#endif
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (0);
}
