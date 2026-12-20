/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef GEMV_Z_HOST_FIXTURE_H
#define GEMV_Z_HOST_FIXTURE_H

/* Uses the GEMV host runner's common matrix layout and error assertions. */
typedef cublasStatus_t (*zgemv_fn)(cublasHandle_t, cublasOperation_t, int,
    int, const cuDoubleComplex *, const cuDoubleComplex *, int,
    const cuDoubleComplex *, int, const cuDoubleComplex *, cuDoubleComplex *, int);

static void
check_zgemv_errors(zgemv_fn run, cublasHandle_t h, set_mode_fn set_mode,
    const cuDoubleComplex *alpha, const cuDoubleComplex *a,
    const cuDoubleComplex *x, const cuDoubleComplex *beta, cuDoubleComplex *y)
{
#define CALL(H, OP, M, N, L, X, Y) run(H, OP, M, N, alpha, a, L, x, X, beta, y, Y)
	GEMV_ERRORS(CALL, h);
#define POINTERS(ALPHA, A, X, BETA, Y) run(h, CUBLAS_OP_N, ROWS, COLS, \
    ALPHA, A, LD, X, 1, BETA, Y, 1)
	GEMV_POINTER_ERRORS(POINTERS, alpha, a, x, beta, y);
#undef POINTERS
#undef CALL
	status("matrix byte extent overflows address space", run(h,
	    CUBLAS_OP_N, INT_MAX, INT_MAX, alpha, a, INT_MAX, x, 1, beta,
	    y, 1), CUBLAS_STATUS_INVALID_VALUE);
	status("input byte extent overflows address space", run(h,
	    CUBLAS_OP_N, 1, INT_MAX, alpha, a, 1, x, INT_MIN, beta,
	    y, 1), CUBLAS_STATUS_INVALID_VALUE);
	status("output byte extent overflows address space", run(h,
	    CUBLAS_OP_N, INT_MAX, 1, alpha, a, INT_MAX, x, 1, beta,
	    y, INT_MIN), CUBLAS_STATUS_INVALID_VALUE);
	check("pointer mode setter exported", set_mode != NULL);
	if (set_mode == NULL)
		return;
	status("select device scalars", set_mode(h, CUBLAS_POINTER_MODE_DEVICE),
	    CUBLAS_STATUS_SUCCESS);
	status("host GEMV refuses device scalars", run(h, CUBLAS_OP_N,
	    ROWS, COLS, alpha, a, LD, x, 1, beta, y, 1),
	    CUBLAS_STATUS_NOT_SUPPORTED);
	status("restore host scalars", set_mode(h, CUBLAS_POINTER_MODE_HOST),
	    CUBLAS_STATUS_SUCCESS);
}

static void
run_zgemv(zgemv_fn run, cublasHandle_t h, set_mode_fn set_mode)
{
	/* This perturbation survives FP64 arithmetic only. */
	const double epsilon = 0x1p-40;
	const cuDoubleComplex one_z = {.x = 1.0};
	const cuDoubleComplex zero_z = {0};
	const cuDoubleComplex a[MATRIX_STORAGE] = {
		[0] = {.x = 1.0 + epsilon, .y = 2.0},
		[1] = {.x = 1.0, .y = 1.0},
		[LD] = {.x = 3.0, .y = 4.0},
		[LD + 1] = {.x = -1.0, .y = 3.0},
		[LD * (COLS - 1)] = {.x = 5.0, .y = 6.0},
	};
	const cuDoubleComplex x[REVERSE_STORAGE] = {
		[0] = {.x = 2.0}, [NONUNIT] = {.x = 1.0},
	};
	const cuDoubleComplex saved[REVERSE_STORAGE] = {
		[0] = {.x = NAN, .y = NAN}, [1] = {.x = PAD_VALUE},
		[NONUNIT] = {.x = NAN, .y = NAN}, [NONUNIT + 1] = {.x = PAD_VALUE},
		[REVERSE_STORAGE - 1] = {.x = NAN, .y = NAN},
	};
	const double real[COLS] = {5.0, 1.0, 3.0 + epsilon};
	const double imag[COLS] = {6.0, 10.0, 4.0};
	cuDoubleComplex y[REVERSE_STORAGE];

	memcpy(y, saved, sizeof(y));
	check_zgemv_errors(run, h, set_mode, &one_z, a, x, &zero_z, y);
	check("rejected and empty requests preserve output",
	    memcmp(y, saved, sizeof(y)) == 0);
	const cublasOperation_t transposes[] = {CUBLAS_OP_T, CUBLAS_OP_C};

	for (size_t mode = 0; mode < sizeof(transposes) / sizeof(transposes[0]);
	    mode++) {
		const cublasOperation_t op = transposes[mode];
		const double sign = op == CUBLAS_OP_C ? -1.0 : 1.0;

		memcpy(y, saved, sizeof(y));
		status("reversed transpose with zero beta", run(h, op, ROWS,
		    COLS, &one_z, a, LD, x, -NONUNIT, &zero_z, y, -NONUNIT),
		    CUBLAS_STATUS_SUCCESS);
		for (size_t i = 0; i < COLS; i++)
			check("FP64 transpose preserves both components",
			    y[i * NONUNIT].x == real[i] &&
			    y[i * NONUNIT].y == sign * imag[i]);
		check("transpose preserves output padding",
		    y[1].x == PAD_VALUE && y[NONUNIT + 1].x == PAD_VALUE);
	}
	status("no-transpose product with zero alpha", run(h, CUBLAS_OP_N,
	    ROWS, COLS, &zero_z, a, LD, saved, 1, &one_z, y, 1),
	    CUBLAS_STATUS_SUCCESS);
	check("zero alpha preserves output with NaN input and unit beta",
	    y[0].x == real[0] && y[0].y == -imag[0] &&
	    y[1].x == PAD_VALUE && y[1].y == 0.0);
	status("complex FP64 product without transpose", run(h, CUBLAS_OP_N,
	    ROWS, COLS, &one_z, a, LD, x, 1, &zero_z, y, 1),
	    CUBLAS_STATUS_SUCCESS);
	/* The three logical input elements are 2, 0 and 1. */
	const double first_real = 7.0 + 2.0 * epsilon;
	check("no-transpose result uses both matrix dimensions",
	    y[0].x == first_real && y[0].y == 10.0 &&
	    y[1].x == 2.0 && y[1].y == 2.0);
}

#endif /* GEMV_Z_HOST_FIXTURE_H */
