/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <limits.h>
#include <math.h>
#include <string.h>

#include "geam_fixture.h"

static void
check_omitted(cublasHandle_t handle)
{
	const scalar ignored[] = { V(NAN, NAN) };
	scalar c[COLS * LD];

	memcpy(c, initial, sizeof(c));
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &zero,
	    NULL, LD, &one, input_a, LD, c, LD) == CUBLAS_STATUS_SUCCESS);
	CHECK(MATCH(c[0], 1, 0) && MATCH(c[7], 6, 0) && MATCH(c[8], 90, 0));
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &one,
	    input_a, LD, &zero, NULL, LD, c, LD) == CUBLAS_STATUS_SUCCESS);
	CHECK(MATCH(c[0], 1, 0) && MATCH(c[7], 6, 0) && MATCH(c[8], 90, 0));
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &zero,
	    ignored, LD, &zero, NULL, LD, c, LD) == CUBLAS_STATUS_SUCCESS);
	for (int j = 0; j < COLS; j++)
		CHECK(MATCH(c[j * LD], 0, 0) && MATCH(c[j * LD + 1], 0, 0) &&
		    MATCH(c[j * LD + 2], 90, 0));
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &zero,
	    NULL, LD, &zero, NULL, LD, c, LD) == CUBLAS_STATUS_SUCCESS);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &one,
	    NULL, LD, &zero, NULL, LD, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_in_place(cublasHandle_t handle)
{
	scalar c[COLS * LD];

	memcpy(c, input_a, sizeof(c));
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_T, ROWS, COLS, &two,
	    c, LD, &neg, input_bt, B_LD, c, LD) == CUBLAS_STATUS_SUCCESS);
	check_rectangular(c, 77);
	memcpy(c, input_a, sizeof(c));
	CHECK(GEAM(handle, CUBLAS_OP_T, CUBLAS_OP_N, ROWS, COLS, &neg,
	    input_bt, B_LD, &two, c, LD, c, LD) == CUBLAS_STATUS_SUCCESS);
	check_rectangular(c, 77);
	CHECK(GEAM(handle, CUBLAS_OP_T, CUBLAS_OP_N, ROWS, COLS, &one,
	    c, LD, &one, input_a, LD, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &one,
	    input_a, LD, &one, c, ROWS, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &one,
	    c + 1, LD, &one, input_a, LD, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
	check_rectangular(c, 77);
}

static void
check_invalid(cublasHandle_t handle)
{
	scalar c[COLS * LD];

	memcpy(c, initial, sizeof(c));
	CHECK(GEAM(NULL, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &one,
	    input_a, LD, &one, input_a, LD, c, LD) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(GEAM(handle, CUBLAS_OP_CONJG, CUBLAS_OP_N, ROWS, COLS, &one,
	    input_a, LD, &one, input_a, LD, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, -1, COLS, &one,
	    input_a, LD, &one, input_a, LD, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_T, ROWS, COLS, &one,
	    input_a, LD, &zero, NULL, ROWS, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, NULL,
	    input_a, LD, &zero, NULL, LD, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &zero,
	    NULL, LD, NULL, input_a, LD, c, LD) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, INT_MAX, INT_MAX, &one,
	    input_a, INT_MAX, &zero, NULL, INT_MAX, c, INT_MAX) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, 0, COLS, &one,
	    NULL, 1, &one, NULL, 1, NULL, 1) == CUBLAS_STATUS_SUCCESS);
	CHECK(memcmp(c, initial, sizeof(c)) == 0);
}

#if GEAM_KIND >= 3
static void
check_conjugate(cublasHandle_t handle)
{
	const scalar alpha = V(1, 1);
	const scalar a[] = { V(1, 1), V(2, 3) };
	scalar c[ROWS];

	CHECK(GEAM(handle, CUBLAS_OP_C, CUBLAS_OP_N, ROWS, 1, &alpha,
	    a, 1, &zero, NULL, ROWS, c, ROWS) == CUBLAS_STATUS_SUCCESS);
	CHECK(MATCH(c[0], 2, 0) && MATCH(c[1], 5, -1));
}
#endif

int
main(void)
{
	cublasHandle_t handle;
	scalar c[COLS * LD];

	CHECK(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	memcpy(c, initial, sizeof(c));
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_T, ROWS, COLS, &two,
	    input_a, LD, &neg, input_bt, B_LD, c, LD) == CUBLAS_STATUS_SUCCESS);
	check_rectangular(c, 90);
	check_omitted(handle);
	check_in_place(handle);
	check_invalid(handle);
#if GEAM_KIND >= 3
	check_conjugate(handle);
#endif
	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(GEAM(handle, CUBLAS_OP_N, CUBLAS_OP_N, ROWS, COLS, &one,
	    input_a, LD, &zero, NULL, LD, c, LD) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (EXIT_SUCCESS);
}
