/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <cublas_v2.h>
#ifdef VECTOR_DOT_DEVICE
#include "vector_dot_device_fixture.h"
#endif

#ifdef VECTOR_TEST_DOUBLE
typedef double real;
typedef cuDoubleComplex complex_value;
#define NORM cublasDznrm2
#define REAL_EPSILON DBL_EPSILON
#define REAL_MINIMUM DBL_MIN
#define REAL_MAXIMUM DBL_MAX
#else
typedef float real;
typedef cuComplex complex_value;
#define NORM cublasScnrm2
#define REAL_EPSILON FLT_EPSILON
#define REAL_MINIMUM FLT_MIN
#define REAL_MAXIMUM FLT_MAX
#endif

enum {
	COMPLEX_COUNT = 2, STRIDE = 2, SPAN = (COMPLEX_COUNT - 1) * STRIDE + 1,
	SHORT_LEG = 3, LONG_LEG = 4, EXPECTED_NORM = 5,
	SUBNORMAL_DIVISOR = 4, LARGE_DIVISOR = 8, ROUNDING_HEADROOM = 8
};
enum extent { ORDINARY, SUBNORMAL, LARGE, EXTENT_COUNT };
enum result_id {
	NORM_VALUE = 0, NORM_PRECISE = EXTENT_COUNT, EMPTY_COUNT,
	EMPTY_ZERO_INC, EMPTY_NEGATIVE_INC, OUTPUT_COUNT
};

static const real scales[EXTENT_COUNT] = {
	[ORDINARY] = 1,
	[SUBNORMAL] = REAL_MINIMUM / SUBNORMAL_DIVISOR,
	[LARGE] = REAL_MAXIMUM / LARGE_DIVISOR
};
static const real sentinel = -91;

struct results {
	real values[OUTPUT_COUNT];
	real canary;
};

struct fixture {
	complex_value x[EXTENT_COUNT][SPAN], precise;
	struct results out;
};

static struct fixture
make_fixture(void)
{
	struct fixture args = {
		.precise = { .x = 1 + REAL_EPSILON },
		.out = { .canary = sentinel }
	};

	for (int i = 0; i < EXTENT_COUNT; i++) {
		args.x[i][0].x = SHORT_LEG * scales[i];
		args.x[i][1] = (complex_value){ .x = sentinel, .y = sentinel };
		args.x[i][STRIDE].y = -LONG_LEG * scales[i];
	}
	for (int i = 0; i < OUTPUT_COUNT; i++)
		args.out.values[i] = sentinel;
	return (args);
}

static void
check_invalid(cublasHandle_t handle, const complex_value *x, real *out)
{
	const void *past_span = (const void *)(uintptr_t)UINTPTR_MAX;

	assert(NORM(NULL, COMPLEX_COUNT, x, STRIDE, out) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(NORM(handle, COMPLEX_COUNT, x, STRIDE, NULL) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(NORM(handle, 0, NULL, 0, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	assert(NORM(handle, COMPLEX_COUNT, NULL, STRIDE, out) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(NORM(handle, INT_MAX, x, INT_MAX, out) == CUBLAS_STATUS_INVALID_VALUE);
	assert(NORM(handle, 1, past_span, 1, out) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
run_cases(cublasHandle_t handle, const struct fixture *args, real *out)
{
	for (int i = NORM_VALUE; i < NORM_PRECISE; i++)
		assert(NORM(handle, COMPLEX_COUNT, args->x[i], STRIDE, &out[i]) ==
		    CUBLAS_STATUS_SUCCESS);
	assert(NORM(handle, 1, &args->precise, INT_MAX, &out[NORM_PRECISE]) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(NORM(handle, -1, NULL, STRIDE, &out[EMPTY_COUNT]) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(NORM(handle, COMPLEX_COUNT, NULL, 0, &out[EMPTY_ZERO_INC]) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(NORM(handle, COMPLEX_COUNT, NULL, -STRIDE, &out[EMPTY_NEGATIVE_INC]) ==
	    CUBLAS_STATUS_SUCCESS);
}

static void
verify_empty(const struct results *out)
{
	for (int i = EMPTY_COUNT; i < OUTPUT_COUNT; i++)
		assert(out->values[i] == 0 && !signbit(out->values[i]));
	assert(out->canary == sentinel);
}

static void
verify_values(const struct results *out)
{
	const double tolerance = ROUNDING_HEADROOM * REAL_EPSILON;

	for (int i = NORM_VALUE; i < NORM_PRECISE; i++) {
		assert(isfinite(out->values[i]));
		assert(fabs((double)(out->values[i] / scales[i] - EXPECTED_NORM)) <= tolerance);
	}
	assert(out->values[NORM_PRECISE] == 1 + REAL_EPSILON);
	verify_empty(out);
}

static void
verify_untouched(const struct results *out)
{
	for (int i = 0; i < OUTPUT_COUNT; i++)
		assert(out->values[i] == sentinel);
	assert(out->canary == sentinel);
}

#ifdef VECTOR_DOT_DEVICE
static void
check_launch_failure(cublasHandle_t handle, const complex_value *x,
    real *device_out)
{
	cudaStream_t closed;
	real host_out = sentinel;

	assert(cudaStreamCreate(&closed) == cudaSuccess);
	assert(cublasSetStream(handle, closed) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(closed) == cudaSuccess);
	assert(NORM(handle, COMPLEX_COUNT, x, STRIDE, &host_out) ==
	    CUBLAS_STATUS_EXECUTION_FAILED);
	assert(host_out == sentinel);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(NORM(handle, COMPLEX_COUNT, x, STRIDE, device_out) ==
	    CUBLAS_STATUS_EXECUTION_FAILED);
}

static void
run_device(cublasHandle_t handle, const struct fixture *initial, bool fake,
    bool invalid_only)
{
	cudaStream_t stream;
	struct fixture *device = open_dot_device(handle, &stream, initial,
	    sizeof(*initial));
	struct results readback = initial->out;

	check_invalid(handle, device->x[ORDINARY], device->out.values);
	if (!invalid_only)
		run_cases(handle, device, device->out.values);
	read_dot_results(stream, &readback, &device->out, sizeof(readback));
	if (fake || invalid_only)
		verify_untouched(&readback);
	else
		verify_values(&readback);

	if (!invalid_only) {
		assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
		    CUBLAS_STATUS_SUCCESS);
		run_cases(handle, device, readback.values);
		if (fake) {
			verify_empty(&readback);
			check_launch_failure(handle, device->x[ORDINARY],
			    device->out.values);
		} else {
			verify_values(&readback);
		}
	}
	assert(cudaFree(device) == cudaSuccess);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
}
#else
static void
verify_nonfinite(cublasHandle_t handle)
{
	const complex_value infinity = { .x = 1, .y = INFINITY };
	const complex_value nan = { .x = 1, .y = NAN };
	const complex_value zero = { .x = -0.0, .y = -0.0 };
	real out;

	assert(NORM(handle, 1, &infinity, STRIDE, &out) == CUBLAS_STATUS_SUCCESS);
	assert(isinf(out) && out > 0);
	assert(NORM(handle, 1, &nan, STRIDE, &out) == CUBLAS_STATUS_SUCCESS);
	assert(isnan(out));
	assert(NORM(handle, 1, &zero, STRIDE, &out) == CUBLAS_STATUS_SUCCESS);
	assert(out == 0 && !signbit(out));
}
#endif

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	struct fixture args = make_fixture();

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
#ifdef VECTOR_DOT_DEVICE
	const struct dot_test_mode mode = read_dot_test_mode(argc, argv);

	run_device(handle, &args, mode.fake, mode.invalid_only);
#else
	(void)argc;
	(void)argv;
	check_invalid(handle, args.x[ORDINARY], args.out.values);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(NORM(handle, COMPLEX_COUNT, args.x[ORDINARY], STRIDE, args.out.values) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	verify_untouched(&args.out);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	run_cases(handle, &args, args.out.values);
	verify_values(&args.out);
	verify_nonfinite(handle);
#endif
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (0);
}
