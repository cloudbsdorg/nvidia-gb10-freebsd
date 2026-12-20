/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <float.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include <cublas_v2.h>
#ifdef VECTOR_DOT_DEVICE
#include <dlfcn.h>

#include "vector_dot_device_fixture.h"
#endif

#ifdef VECTOR_TEST_DOUBLE
typedef cuDoubleComplex input_t;
#define ABSOLUTE cublasIzamax
#define ROUNDING_IMAGINARY DBL_EPSILON
#define PRECISE_RESULT 2
#define SPAN_PROBE_STRIDE (INT_MAX / DOUBLE_COMPLEX_SPAN_DIVISOR)
#else
typedef cuComplex input_t;
#define ABSOLUTE cublasIcamax
#define ROUNDING_IMAGINARY (FLT_EPSILON / ROUNDING_DIVISOR)
#define PRECISE_RESULT 1
#define SPAN_PROBE_STRIDE (INT_MAX / SINGLE_COMPLEX_SPAN_DIVISOR)
#endif

typedef int output_t;

enum {
	COUNT = 4, STRIDE = 2, STORAGE = (COUNT - 1) * STRIDE + 1,
	PRECISION_COUNT = 2, ROUNDING_DIVISOR = 4,
	SINGLE_COMPLEX_SPAN_DIVISOR = 2, DOUBLE_COMPLEX_SPAN_DIVISOR = 4,
	STRIDED_RESULT = 2, SINGLE_RESULT = 1
};
enum result_id {
	STRIDED, PRECISE, SINGLE, RESULT_WIDTH_CANARY, EMPTY_COUNT, EMPTY_NEGATIVE_COUNT,
	EMPTY_ZERO_STRIDE, EMPTY_NEGATIVE_STRIDE, RESULT_COUNT
};

static const output_t sentinel = -91;

struct results {
	output_t value[RESULT_COUNT];
	output_t canary;
};

struct fixture {
	input_t strided[STORAGE], precise[PRECISION_COUNT];
	struct results out;
};

static struct fixture
make_fixture(void)
{
	/* Logical magnitudes are 6, 8, 8, 6. Padding dominates each of them. */
	struct fixture args = {
		.strided = {
			[0] = { .x = 6 },
			[STRIDE] = { .x = 4, .y = -4 },
			[STRIDE + STRIDE] = { .x = -3, .y = 5 },
			[STORAGE - 1] = { .x = -2, .y = 4 }
		},
		.precise = {
			[0] = { .x = 1 }, [1] = { .x = 1, .y = ROUNDING_IMAGINARY }
		},
		.out = { .canary = sentinel }
	};
	for (int i = 1; i < STORAGE; i += STRIDE)
		args.strided[i].x = sentinel;
	for (int i = 0; i < RESULT_COUNT; i++)
		args.out.value[i] = sentinel;
	return (args);
}

static void
check_invalid(cublasHandle_t handle, const input_t *x, output_t *out)
{
	const void *past_span = (const void *)(uintptr_t)UINTPTR_MAX;
	const struct {
		int count, stride;
		const input_t *input;
		output_t *result;
	} invalid[] = {
		{ .count = COUNT, .stride = STRIDE, .input = x, .result = NULL },
		{ .count = 0, .stride = 0, .input = NULL, .result = NULL },
		{ .count = COUNT, .stride = STRIDE, .input = NULL, .result = out },
		/* The span fits the component width but exceeds the complex width. */
		{ .count = INT_MAX, .stride = SPAN_PROBE_STRIDE, .input = x, .result = out },
		{ .count = 1, .stride = 1, .input = past_span, .result = out }
	};

	assert(ABSOLUTE(NULL, COUNT, x, STRIDE, out) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
		assert(ABSOLUTE(handle, invalid[i].count, invalid[i].input,
		    invalid[i].stride, invalid[i].result) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
run_cases(cublasHandle_t handle, const struct fixture *args, output_t *out)
{
	const struct {
		enum result_id id;
		int count, stride;
		const input_t *input;
	} cases[] = {
		{ .id = STRIDED, .count = COUNT, .stride = STRIDE, .input = args->strided },
		{ .id = PRECISE, .count = PRECISION_COUNT, .stride = 1, .input = args->precise },
		{ .id = SINGLE, .count = 1, .stride = INT_MAX, .input = args->precise },
		{ .id = EMPTY_COUNT, .count = 0, .stride = STRIDE },
		{ .id = EMPTY_NEGATIVE_COUNT, .count = -1, .stride = STRIDE },
		{ .id = EMPTY_ZERO_STRIDE, .count = COUNT, .stride = 0 },
		{ .id = EMPTY_NEGATIVE_STRIDE, .count = COUNT, .stride = -STRIDE }
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
		assert(ABSOLUTE(handle, cases[i].count, cases[i].input, cases[i].stride,
		    &out[cases[i].id]) == CUBLAS_STATUS_SUCCESS);
}

static void
verify_empty(const struct results *out)
{
	for (int i = EMPTY_COUNT; i < RESULT_COUNT; i++)
		assert(out->value[i] == 0);
	assert(out->value[RESULT_WIDTH_CANARY] == sentinel);
	assert(out->canary == sentinel);
}

static void
verify_values(const struct results *out)
{
	assert(out->value[STRIDED] == STRIDED_RESULT);
	assert(out->value[PRECISE] == PRECISE_RESULT);
	assert(out->value[SINGLE] == SINGLE_RESULT);
	verify_empty(out);
}

static void
verify_untouched(const struct results *out)
{
	for (int i = 0; i < RESULT_COUNT; i++)
		assert(out->value[i] == sentinel);
	assert(out->canary == sentinel);
}

#ifdef VECTOR_DOT_DEVICE
static size_t refused_allocation_width;

/* Refuse only the host-result scratch allocation requested by the test. */
cudaError_t
cudaMalloc(void **pointer, size_t bytes)
{
	typedef cudaError_t (*allocate_fn)(void **, size_t);
	const allocate_fn forward = (allocate_fn)dlsym(RTLD_NEXT, "cudaMalloc");

	if (refused_allocation_width != 0) {
		assert(bytes == refused_allocation_width);
		return (cudaErrorMemoryAllocation);
	}
	assert(forward != NULL);
	return (forward(pointer, bytes));
}

static void
check_allocation_failure(cublasHandle_t handle, const input_t *x)
{
	output_t out = sentinel;

	refused_allocation_width = sizeof(out);
	assert(ABSOLUTE(handle, COUNT, x, STRIDE, &out) ==
	    CUBLAS_STATUS_ALLOC_FAILED);
	refused_allocation_width = 0;
	assert(out == sentinel);
}

static void
run_device(cublasHandle_t handle, const struct fixture *initial, struct dot_test_mode mode)
{
	cudaStream_t stream;
	struct fixture *device = open_dot_device(handle, &stream, initial, sizeof(*initial));
	struct results readback = initial->out;

	check_invalid(handle, device->strided, device->out.value);
	if (!mode.invalid_only)
		run_cases(handle, device, device->out.value);
	read_dot_results(stream, &readback, &device->out, sizeof(readback));
	if (mode.fake || mode.invalid_only)
		verify_untouched(&readback);
	else
		verify_values(&readback);
	if (!mode.invalid_only) {
		assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
		    CUBLAS_STATUS_SUCCESS);
		run_cases(handle, device, readback.value);
		if (mode.fake) {
			verify_empty(&readback);
			check_allocation_failure(handle, device->strided);
			output_t host_out = sentinel;
			CHECK_CLOSED_UNARY_REDUCTION(ABSOLUTE, handle, COUNT,
			    device->strided, STRIDE, host_out, device->out.value);
			assert(host_out == sentinel);
		} else {
			verify_values(&readback);
		}
	}
	assert(cudaFree(device) == cudaSuccess);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
}
#endif

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	struct fixture args = make_fixture();

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
#ifdef VECTOR_DOT_DEVICE
	run_device(handle, &args, read_dot_test_mode(argc, argv));
#else
	(void)argc;
	(void)argv;
	check_invalid(handle, args.strided, args.out.value);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(ABSOLUTE(handle, COUNT, args.strided, STRIDE, args.out.value) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	verify_untouched(&args.out);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	run_cases(handle, &args, args.out.value);
	verify_values(&args.out);
#endif
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (0);
}
