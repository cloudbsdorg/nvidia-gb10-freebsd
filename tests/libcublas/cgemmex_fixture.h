/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_CGEMMEX_FIXTURE_H
#define CUBLAS_CGEMMEX_FIXTURE_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <cublas_v2.h>

#define CHECK(test) do {                                                     \
	if (!(test)) {                                                        \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test);     \
		exit(EXIT_FAILURE);                                           \
	}                                                                     \
} while (0)

enum { ROWS = 2, COLS = 1, INNER = 2, A_LD = 3, B_LD = 3, C_LD = 3 };
static const cuComplex alpha = { 1, -1 }, beta = { 0, 2 };
static const cuComplex initial[C_LD] = { {3, 4}, {5, -2}, {71, 72} };
static const cuComplex a_float[ROWS * A_LD] = {
	{2, -128}, {-1, 3}, {91, 92}, {4, 2}, {5, -6}, {93, 94}
};
static const cuComplex b_float[COLS * B_LD] = {{1, 2}, {-3, 4}, {95, 96}};
static const int8_t a_byte[2 * ROWS * A_LD] = {
	2, -128, -1, 3, 91, 92, 4, 2, 5, -6, 93, 94
};
static const int8_t b_byte[2 * COLS * B_LD] = { 1, 2, -3, 4, 95, 96 };

struct gemm_case {
	cublasHandle_t handle;
	const void *a, *b;
	cuComplex *c;
	cudaDataType_t dtype;
};

static cublasStatus_t
typed_gemm(const struct gemm_case *job, const cuComplex *a, const cuComplex *b)
{
	return (cublasCgemmEx(job->handle, CUBLAS_OP_C, CUBLAS_OP_N, ROWS, COLS, INNER,
	    a, job->a, job->dtype, A_LD, job->b, job->dtype, B_LD,
	    b, job->c, CUDA_C_32F, C_LD));
}

static void
check_output(const cuComplex *out, int scaled)
{
	CHECK(out[0].x == (scaled ? -110 : -102) && out[0].y == (scaled ? 382 : 376));
	CHECK(out[1].x == (scaled ? -19 : -23) && out[1].y == (scaled ? 49 : 39));
	CHECK(out[2].x == 71 && out[2].y == 72);
}
#endif
