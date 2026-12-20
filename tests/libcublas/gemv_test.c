/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * GEMV host-backend conformance. Resolve each entry to turn a missing export
 * into an isolated test failure, including before the SDK declares the entry.
 */
#include <dlfcn.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cublas_v2.h>
#include <cuComplex.h>
#include <vector_types.h>

/* cuComplex uses the CUDA float2 ABI. */
typedef float2 test_complex;
typedef cublasStatus_t (*sgemv_fn)(cublasHandle_t, cublasOperation_t, int,
    int, const float *, const float *, int, const float *, int,
    const float *, float *, int);
typedef cublasStatus_t (*dgemv_fn)(cublasHandle_t, cublasOperation_t, int,
    int, const double *, const double *, int, const double *, int,
    const double *, double *, int);
typedef cublasStatus_t (*cgemv_fn)(cublasHandle_t, cublasOperation_t, int,
    int, const test_complex *, const test_complex *, int,
    const test_complex *, int, const test_complex *, test_complex *, int);
typedef cublasStatus_t (*batch_fn)(cublasHandle_t, cublasOperation_t, int,
    int, const float *, const float *const *, int, const float *const *,
    int, const float *, float *const *, int, int);
typedef cublasStatus_t (*strided_fn)(cublasHandle_t, cublasOperation_t, int,
    int, const float *, const float *, int, long long, const float *, int,
    long long, const float *, float *, int, long long, int);
typedef cublasStatus_t (*create_fn)(cublasHandle_t *);
typedef cublasStatus_t (*destroy_fn)(cublasHandle_t);
typedef cublasStatus_t (*set_mode_fn)(cublasHandle_t, cublasPointerMode_t);

/* A two-row, three-column matrix with one padding entry per column. */
enum { ROWS = 2, COLS = 3, LD = ROWS + 1, MATRIX_STORAGE = LD * COLS };
/* Two members exercise all three strided offsets independently. */
enum { BATCH_COUNT = 2, MATRIX_STRIDE = MATRIX_STORAGE + 1,
    INPUT_STRIDE = COLS + 1, OUTPUT_STRIDE = ROWS + 1 };
/* Every other slot is padding when a vector has a nonunit increment. */
enum { NONUNIT = 2, REVERSE_STORAGE = 1 + (COLS - 1) * NONUNIT };
#define PAD_VALUE (-777.0f)
static const float one = 1.0f;
static const float zero = 0.0f;
static const float scale = 2.0f;
/* GEMV supports N, T and C. CONJG without transposition is outside that set. */
static const cublasOperation_t invalid_op = CUBLAS_OP_CONJG;
static const char *entry;
static unsigned failures;

static void
check(const char *description, bool success)
{
	if (!success) {
		fprintf(stderr, "FAIL %s: %s\n", entry, description);
		failures++;
	}
}

static void
status(const char *description, cublasStatus_t actual, cublasStatus_t want)
{
	if (actual != want) {
		fprintf(stderr, "FAIL %s: %s, got %d, expected %d\n", entry,
		    description, actual, want);
		failures++;
	}
}

/* Reuse the same argument validation cases without changing the fixture. */
#define GEMV_ERRORS(CALL, HANDLE) do {                                         \
	status("null handle", CALL(NULL, CUBLAS_OP_N, ROWS, COLS, LD, 1, 1),    \
	    CUBLAS_STATUS_NOT_INITIALIZED);                                    \
	status("invalid operation", CALL(HANDLE, invalid_op, ROWS, COLS, LD, 1, 1), \
	    CUBLAS_STATUS_INVALID_VALUE);                                      \
	status("negative rows", CALL(HANDLE, CUBLAS_OP_N, -1, COLS, LD, 1, 1), \
	    CUBLAS_STATUS_INVALID_VALUE);                                      \
	status("negative columns", CALL(HANDLE, CUBLAS_OP_N, ROWS, -1, LD, 1, 1), \
	    CUBLAS_STATUS_INVALID_VALUE);                                      \
	status("short leading dimension with transpose",                      \
	    CALL(HANDLE, CUBLAS_OP_T, ROWS, COLS, ROWS - 1, 1, 1),              \
	    CUBLAS_STATUS_INVALID_VALUE);                                      \
	status("zero input increment", CALL(HANDLE, CUBLAS_OP_N, ROWS, COLS, LD, 0, 1), \
	    CUBLAS_STATUS_INVALID_VALUE);                                      \
	status("zero output increment", CALL(HANDLE, CUBLAS_OP_N, ROWS, COLS, LD, 1, 0), \
	    CUBLAS_STATUS_INVALID_VALUE);                                      \
	status("zero rows", CALL(HANDLE, CUBLAS_OP_N, 0, COLS, LD, 1, 1),      \
	    CUBLAS_STATUS_SUCCESS);                                            \
	status("zero columns", CALL(HANDLE, CUBLAS_OP_N, ROWS, 0, LD, 1, 1),   \
	    CUBLAS_STATUS_SUCCESS);                                            \
} while (0)


/* Positive dimensions, host scalar mode and nonzero alpha require the operands. */
#define GEMV_POINTER_ERRORS(CALL, ALPHA, A, X, BETA, Y) do {                 \
	status("null alpha", CALL(NULL, A, X, BETA, Y),                     \
	    CUBLAS_STATUS_INVALID_VALUE);                                  \
	status("null matrix", CALL(ALPHA, NULL, X, BETA, Y),                \
	    CUBLAS_STATUS_INVALID_VALUE);                                  \
	status("null input vector", CALL(ALPHA, A, NULL, BETA, Y),          \
	    CUBLAS_STATUS_INVALID_VALUE);                                  \
	status("null beta", CALL(ALPHA, A, X, NULL, Y),                     \
	    CUBLAS_STATUS_INVALID_VALUE);                                  \
	status("null output vector", CALL(ALPHA, A, X, BETA, NULL),         \
	    CUBLAS_STATUS_INVALID_VALUE);                                  \
} while (0)

static void
run_sgemv(sgemv_fn run, cublasHandle_t h)
{
	const float a[MATRIX_STORAGE] = {1, 2, PAD_VALUE, 3, 4, PAD_VALUE, 5, 6, PAD_VALUE};
	const float x[REVERSE_STORAGE] = {3, PAD_VALUE, 2, PAD_VALUE, 1};
	float y[REVERSE_STORAGE] = {1, PAD_VALUE, 2, PAD_VALUE, 3};
	const float saved[REVERSE_STORAGE] = {1, PAD_VALUE, 2, PAD_VALUE, 3};

#define CALL(H, OP, M, N, L, X, Y) run(H, OP, M, N, &one, a, L, x, X, &scale, y, Y)
	GEMV_ERRORS(CALL, h);
#define POINTERS(ALPHA, A, X, BETA, Y) run(h, CUBLAS_OP_N, ROWS, COLS, \
    ALPHA, A, LD, X, 1, BETA, Y, 1)
	GEMV_POINTER_ERRORS(POINTERS, &one, a, x, &scale, y);
#undef POINTERS
#undef CALL
	check("invalid and empty operations preserve all output",
	    memcmp(y, saved, sizeof(y)) == 0);
	status("reverse-order input and output with padding", run(h,
	    CUBLAS_OP_N, ROWS, COLS, &one, a, LD, x, -NONUNIT, &scale, y,
	    -NONUNIT), CUBLAS_STATUS_SUCCESS);
	/* A * [1,2,3] is [22,28]. Logical y starts at physical index 2. */
	check("y = A*x + 2*y in reverse order", y[0] == 30 && y[NONUNIT] == 26 &&
	    y[1] == PAD_VALUE && y[NONUNIT + 1] == PAD_VALUE && y[REVERSE_STORAGE - 1] == 3);

	for (size_t i = 0; i < COLS; i++)
		y[i] = NAN;
	status("transpose with beta zero", run(h, CUBLAS_OP_T, ROWS, COLS,
	    &one, a, LD, x, NONUNIT, &zero, y, 1), CUBLAS_STATUS_SUCCESS);
	/* A^T * [3,2] is [7,17,27]. */
	check("transpose result ignores previous NaNs", y[0] == 7 &&
	    y[1] == 17 && y[NONUNIT] == 27);

	const float unused_x[COLS] = {NAN, NAN, NAN};
	const float previous[ROWS] = {y[0], y[1]};

	status("zero product scale skips unused vector", run(h, CUBLAS_OP_N,
	    ROWS, COLS, &zero, a, LD, unused_x, 1, &scale, y, 1),
	    CUBLAS_STATUS_SUCCESS);
	check("only beta scales the result", y[0] == scale * previous[0] &&
	    y[1] == scale * previous[1]);
}

static void
run_dgemv(dgemv_fn run, cublasHandle_t h)
{
	const double one_d = 1.0;
	const double zero_d = 0.0;
	/* A number representable in double precision but not single precision. */
	const double precise = 0x1.000000001p0;
	const double a[MATRIX_STORAGE] = {precise};
	const double x[COLS] = {1, 0, 0};
	double y[ROWS] = {0};

#define CALL(H, OP, M, N, L, X, Y) run(H, OP, M, N, &one_d, a, L, x, X, &zero_d, y, Y)
	GEMV_ERRORS(CALL, h);
#define POINTERS(ALPHA, A, X, BETA, Y) run(h, CUBLAS_OP_N, ROWS, COLS, \
    ALPHA, A, LD, X, 1, BETA, Y, 1)
	GEMV_POINTER_ERRORS(POINTERS, &one_d, a, x, &zero_d, y);
	status("matrix byte extent overflows address space", run(h,
	    CUBLAS_OP_N, INT_MAX, INT_MAX, &one_d, a, INT_MAX, x, 1,
	    &zero_d, y, 1), CUBLAS_STATUS_INVALID_VALUE);
	status("input vector byte extent overflows address space", run(h,
	    CUBLAS_OP_N, 1, INT_MAX, &one_d, a, 1, x, INT_MIN,
	    &zero_d, y, 1), CUBLAS_STATUS_INVALID_VALUE);
	status("output vector byte extent overflows address space", run(h,
	    CUBLAS_OP_N, INT_MAX, 1, &one_d, a, INT_MAX, x, 1,
	    &zero_d, y, INT_MIN), CUBLAS_STATUS_INVALID_VALUE);
#undef POINTERS
#undef CALL
	check("invalid and empty operations preserve output", y[0] == 0 && y[1] == 0);
	status("FP64 multiplication", run(h, CUBLAS_OP_N, ROWS, COLS, &one_d,
	    a, LD, x, 1, &zero_d, y, 1), CUBLAS_STATUS_SUCCESS);
	check("keeps the low bits of a double", y[0] == precise && y[1] == 0);
}

static void
run_cgemv(cgemv_fn run, cublasHandle_t h)
{
	const test_complex alpha = {.x = 0, .y = 1};
	const test_complex beta = {.x = 1, .y = 1};
	const test_complex a[MATRIX_STORAGE] = {
		[0] = {.x = 1, .y = 2}, [LD] = {.x = 3, .y = 4},
		[LD * (COLS - 1)] = {.x = 5, .y = 6},
	};
	const test_complex x[COLS] = {{.x = 1, .y = 1}};
	test_complex y[COLS] = {{.x = 2, .y = 1}, {0}, {0}};
	const test_complex saved[COLS] = {{.x = 2, .y = 1}, {0}, {0}};

#define CALL(H, OP, M, N, L, X, Y) run(H, OP, M, N, &alpha, a, L, x, X, &beta, y, Y)
	GEMV_ERRORS(CALL, h);
#define POINTERS(ALPHA, A, X, BETA, Y) run(h, CUBLAS_OP_N, ROWS, COLS, \
    ALPHA, A, LD, X, 1, BETA, Y, 1)
	GEMV_POINTER_ERRORS(POINTERS, &alpha, a, x, &beta, y);
#undef POINTERS
#undef CALL
	check("invalid and empty operations preserve output",
	    memcmp(y, saved, sizeof(y)) == 0);
	status("complex conjugate transpose", run(h, CUBLAS_OP_C, ROWS,
	    COLS, &alpha, a, LD, x, 1, &beta, y, 1), CUBLAS_STATUS_SUCCESS);
	/* i * conj(a) * (1+i) + (1+i) * y. */
	check("conjugation and complex scale factors preserve both parts",
	    y[0].x == 2 && y[0].y == 6 && y[1].x == 1 && y[1].y == 7 &&
	    y[COLS - 1].x == 1 && y[COLS - 1].y == 11);
}

#include "gemv_z_host_fixture.h"

struct batch_data {
	float y[BATCH_COUNT * OUTPUT_STRIDE];
	const float *a_members[BATCH_COUNT];
	const float *x_members[BATCH_COUNT];
	float *y_members[BATCH_COUNT];
};

static const float batch_a[BATCH_COUNT * MATRIX_STRIDE] = {
	1, 2, PAD_VALUE, 3, 4, PAD_VALUE, 5, 6, PAD_VALUE, PAD_VALUE,
	6, 5, PAD_VALUE, 4, 3, PAD_VALUE, 2, 1, PAD_VALUE, PAD_VALUE,
};
static const float batch_x[BATCH_COUNT * INPUT_STRIDE] = {
	1, 2, 3, PAD_VALUE, 3, 1, 2, PAD_VALUE,
};

static void
start_batch(struct batch_data *data)
{
	for (size_t i = 0; i < BATCH_COUNT; i++) {
		data->a_members[i] = batch_a + i * MATRIX_STRIDE;
		data->x_members[i] = batch_x + i * INPUT_STRIDE;
		data->y_members[i] = data->y + i * OUTPUT_STRIDE;
	}
	for (size_t i = 0; i < BATCH_COUNT * OUTPUT_STRIDE; i++)
		data->y[i] = PAD_VALUE;
}

static void
check_batch_unwritten(const struct batch_data *data)
{
	for (size_t i = 0; i < BATCH_COUNT * OUTPUT_STRIDE; i++)
		check("invalid and empty operations preserve batch output", data->y[i] == PAD_VALUE);
}

static void
check_batch_values(const struct batch_data *data)
{
	/* The two logical output vectors are [22,28] and [26,20]. */
	check("first member and padding", data->y[0] == 22 && data->y[1] == 28 &&
	    data->y[ROWS] == PAD_VALUE);
	check("second member and padding", data->y[OUTPUT_STRIDE] == 26 &&
	    data->y[OUTPUT_STRIDE + 1] == 20 && data->y[OUTPUT_STRIDE + ROWS] == PAD_VALUE);
}

static void
check_null_batch_members(batch_fn run, cublasHandle_t handle)
{
	struct batch_data data;
	const size_t last = BATCH_COUNT - 1;

	start_batch(&data);
#define POINTER_BATCH() run(handle, CUBLAS_OP_N, ROWS, COLS, &one, \
    data.a_members, LD, data.x_members, 1, &zero, data.y_members, 1, BATCH_COUNT)
	data.a_members[last] = NULL;
	status("null matrix member", POINTER_BATCH(), CUBLAS_STATUS_INVALID_VALUE);
	check_batch_unwritten(&data);

	start_batch(&data);
	data.x_members[last] = NULL;
	status("null input member", POINTER_BATCH(), CUBLAS_STATUS_INVALID_VALUE);
	check_batch_unwritten(&data);

	start_batch(&data);
	data.y_members[last] = NULL;
	status("null output member", POINTER_BATCH(), CUBLAS_STATUS_INVALID_VALUE);
	check_batch_unwritten(&data);
#undef POINTER_BATCH
}

static void
run_batch(batch_fn run, cublasHandle_t h)
{
	struct batch_data data;

	start_batch(&data);
#define BATCH(H, OP, M, N, L, X, Y, COUNT) run(H, OP, M, N, &one, \
    data.a_members, L, data.x_members, X, &zero, data.y_members, Y, COUNT)
#define CALL(H, OP, M, N, L, X, Y) BATCH(H, OP, M, N, L, X, Y, BATCH_COUNT)
	GEMV_ERRORS(CALL, h);
#define POINTERS(ALPHA, A, X, BETA, Y) run(h, CUBLAS_OP_N, ROWS, COLS, \
    ALPHA, A, LD, X, 1, BETA, Y, 1, BATCH_COUNT)
	GEMV_POINTER_ERRORS(POINTERS, &one, data.a_members, data.x_members,
	    &zero, data.y_members);
#undef POINTERS
	status("negative batch count", BATCH(h, CUBLAS_OP_N, ROWS, COLS,
	    LD, 1, 1, -1), CUBLAS_STATUS_INVALID_VALUE);
	status("empty batch", BATCH(h, CUBLAS_OP_N, ROWS, COLS, LD, 1, 1, 0),
	    CUBLAS_STATUS_SUCCESS);
	check_batch_unwritten(&data);
	status("pointer-array batch", CALL(h, CUBLAS_OP_N, ROWS, COLS, LD, 1, 1),
	    CUBLAS_STATUS_SUCCESS);
	check_batch_values(&data);
	check_null_batch_members(run, h);
#undef CALL
#undef BATCH
}

static void
run_strided(strided_fn run, cublasHandle_t h)
{
	struct batch_data data;

	start_batch(&data);
#define BATCH(H, OP, M, N, L, X, Y, COUNT) run(H, OP, M, N, &one, batch_a, L, \
    MATRIX_STRIDE, batch_x, X, INPUT_STRIDE, &zero, data.y, Y, OUTPUT_STRIDE, COUNT)
#define CALL(H, OP, M, N, L, X, Y) BATCH(H, OP, M, N, L, X, Y, BATCH_COUNT)
	GEMV_ERRORS(CALL, h);
#define POINTERS(ALPHA, A, X, BETA, Y) run(h, CUBLAS_OP_N, ROWS, COLS, \
    ALPHA, A, LD, MATRIX_STRIDE, X, 1, INPUT_STRIDE, BETA, Y, 1, \
    OUTPUT_STRIDE, BATCH_COUNT)
	GEMV_POINTER_ERRORS(POINTERS, &one, batch_a, batch_x, &zero, data.y);
#undef POINTERS
	status("negative batch count", BATCH(h, CUBLAS_OP_N, ROWS, COLS,
	    LD, 1, 1, -1), CUBLAS_STATUS_INVALID_VALUE);
	status("empty batch", BATCH(h, CUBLAS_OP_N, ROWS, COLS, LD, 1, 1, 0),
	    CUBLAS_STATUS_SUCCESS);
	status("zero matrix stride", run(h, CUBLAS_OP_N, ROWS, COLS, &one,
	    batch_a, LD, 0, batch_x, 1, INPUT_STRIDE, &zero, data.y, 1,
	    OUTPUT_STRIDE, BATCH_COUNT), CUBLAS_STATUS_INVALID_VALUE);
	status("zero input batch stride", run(h, CUBLAS_OP_N, ROWS, COLS, &one,
	    batch_a, LD, MATRIX_STRIDE, batch_x, 1, 0, &zero, data.y, 1,
	    OUTPUT_STRIDE, BATCH_COUNT), CUBLAS_STATUS_INVALID_VALUE);
	status("zero output batch stride", run(h, CUBLAS_OP_N, ROWS, COLS, &one,
	    batch_a, LD, MATRIX_STRIDE, batch_x, 1, INPUT_STRIDE, &zero,
	    data.y, 1, 0, BATCH_COUNT), CUBLAS_STATUS_INVALID_VALUE);
	status("matrix byte offset overflow", run(h, CUBLAS_OP_N, ROWS, COLS,
	    &one, batch_a, LD, LLONG_MAX, batch_x, 1, INPUT_STRIDE, &zero,
	    data.y, 1, OUTPUT_STRIDE, BATCH_COUNT), CUBLAS_STATUS_INVALID_VALUE);
	status("input byte offset overflow", run(h, CUBLAS_OP_N, ROWS, COLS,
	    &one, batch_a, LD, MATRIX_STRIDE, batch_x, 1, LLONG_MIN,
	    &zero, data.y, 1, OUTPUT_STRIDE, BATCH_COUNT),
	    CUBLAS_STATUS_INVALID_VALUE);
	status("output byte offset overflow", run(h, CUBLAS_OP_N, ROWS, COLS,
	    &one, batch_a, LD, MATRIX_STRIDE, batch_x, 1, INPUT_STRIDE,
	    &zero, data.y, 1, LLONG_MAX, BATCH_COUNT),
	    CUBLAS_STATUS_INVALID_VALUE);
	check_batch_unwritten(&data);
	status("batch strides are measured in elements", CALL(h, CUBLAS_OP_N,
	    ROWS, COLS, LD, 1, 1), CUBLAS_STATUS_SUCCESS);
	check_batch_values(&data);

	start_batch(&data);
	status("negative element strides walk batches backward", run(h,
	    CUBLAS_OP_N, ROWS, COLS, &one, batch_a + MATRIX_STRIDE, LD,
	    -MATRIX_STRIDE, batch_x + INPUT_STRIDE, 1, -INPUT_STRIDE,
	    &zero, data.y + OUTPUT_STRIDE, 1, -OUTPUT_STRIDE, BATCH_COUNT),
	    CUBLAS_STATUS_SUCCESS);
	check_batch_values(&data);
#undef CALL
#undef BATCH
}

static void
reject_device_scalars(void *library, sgemv_fn run, cublasHandle_t handle)
{
	set_mode_fn set_mode = (set_mode_fn)dlsym(library, "cublasSetPointerMode_v2");
	float result = zero;

	check("pointer mode setter exported", set_mode != NULL);
	if (set_mode == NULL)
		return;
	status("select device scalars", set_mode(handle, CUBLAS_POINTER_MODE_DEVICE),
	    CUBLAS_STATUS_SUCCESS);
	status("host GEMV refuses device scalars", run(handle, CUBLAS_OP_N,
	    1, 1, &one, &one, 1, &one, 1, &zero, &result, 1),
	    CUBLAS_STATUS_NOT_SUPPORTED);
	check("refused host GEMV preserves output", result == zero);
	status("restore host scalars", set_mode(handle, CUBLAS_POINTER_MODE_HOST),
	    CUBLAS_STATUS_SUCCESS);
}

int
main(int argc, char **argv)
{
	enum { USAGE_ARGC = 3, LIBRARY_ARG = 1, ENTRY_ARG = 2 };
	cublasHandle_t handle = NULL;
	create_fn create;
	destroy_fn destroy;
	void *library, *symbol;

	if (argc != USAGE_ARGC) {
		fprintf(stderr, "usage: %s library entry\n", argv[0]);
		return (EXIT_FAILURE);
	}
	entry = argv[ENTRY_ARG];
	library = dlopen(argv[LIBRARY_ARG], RTLD_NOW | RTLD_LOCAL);
	if (library == NULL) {
		fprintf(stderr, "FAIL open %s: %s\n", argv[LIBRARY_ARG], dlerror());
		return (EXIT_FAILURE);
	}
	symbol = dlsym(library, entry);
	if (symbol == NULL) {
		fprintf(stderr, "FAIL %s: missing export\n", entry);
		dlclose(library);
		return (EXIT_FAILURE);
	}
	create = (create_fn)dlsym(library, "cublasCreate_v2");
	destroy = (destroy_fn)dlsym(library, "cublasDestroy_v2");
	check("handle entry points exported", create != NULL && destroy != NULL);
	if (failures == 0) {
		status("create handle", create(&handle), CUBLAS_STATUS_SUCCESS);
		if (failures == 0) {
			if (strcmp(entry, "cublasSgemv_v2") == 0) {
				run_sgemv((sgemv_fn)symbol, handle);
				reject_device_scalars(library, (sgemv_fn)symbol, handle);
			} else if (strcmp(entry, "cublasDgemv_v2") == 0)
				run_dgemv((dgemv_fn)symbol, handle);
			else if (strcmp(entry, "cublasCgemv_v2") == 0)
				run_cgemv((cgemv_fn)symbol, handle);
			else if (strcmp(entry, "cublasZgemv_v2") == 0)
				run_zgemv((zgemv_fn)symbol, handle, (set_mode_fn)dlsym(
				    library, "cublasSetPointerMode_v2"));
			else if (strcmp(entry, "cublasSgemvBatched") == 0)
				run_batch((batch_fn)symbol, handle);
			else if (strcmp(entry, "cublasSgemvStridedBatched") == 0)
				run_strided((strided_fn)symbol, handle);
			else
				check("unknown test entry", false);
			status("destroy handle", destroy(handle), CUBLAS_STATUS_SUCCESS);
		}
	}
	dlclose(library);
	if (failures == 0)
		printf("ok %s\n", entry);
	return (failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE);
}
