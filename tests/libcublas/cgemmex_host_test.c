/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <math.h>
#include <string.h>

#include "cgemmex_fixture.h"

static const cuComplex zero = { 0, 0 };


static void
check_arithmetic(const struct gemm_case *job)
{
	memcpy(job->c, initial, sizeof(initial));
	CHECK(typed_gemm(job, &alpha, &beta) == CUBLAS_STATUS_SUCCESS);
	check_output(job->c, 1);
	job->c[0] = job->c[1] = (cuComplex){ NAN, NAN };
	CHECK(typed_gemm(job, &alpha, &zero) == CUBLAS_STATUS_SUCCESS);
	check_output(job->c, 0);
}

static void
check_invalid(cublasHandle_t handle, cuComplex *c)
{
	CHECK(cublasCgemmEx(handle, CUBLAS_OP_N, CUBLAS_OP_N, 1, 1, 1, &alpha,
	    a_float, CUDA_C_32F, 1, b_byte, CUDA_C_8I, 1, &beta, c, CUDA_C_32F,
	    1) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasCgemmEx(handle, CUBLAS_OP_N, CUBLAS_OP_N, 1, 1, 1, &alpha,
	    a_float, CUDA_R_32F, 1, b_float, CUDA_R_32F, 1, &beta, c, CUDA_R_32F,
	    1) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasCgemmEx(handle, CUBLAS_OP_N, CUBLAS_OP_N, 1, 1, 1, &alpha,
	    a_byte, CUDA_C_8I, 1, b_byte, CUDA_C_8I, 1, &beta, c, CUDA_C_8I,
	    1) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasGemmEx(handle, CUBLAS_OP_N, CUBLAS_OP_N, 1, 1, 1, &alpha,
	    a_byte, CUDA_C_8I, 1, b_byte, CUDA_C_8I, 1, &beta, c, CUDA_C_32F,
	    1, CUBLAS_COMPUTE_32F, CUBLAS_GEMM_DEFAULT) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasCgemmEx(handle, CUBLAS_OP_CONJG, CUBLAS_OP_N, 1, 1, 1, &alpha,
	    a_byte, CUDA_C_8I, 1, b_byte, CUDA_C_8I, 1, &beta, c, CUDA_C_32F,
	    1) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasCgemmEx(handle, CUBLAS_OP_C, CUBLAS_OP_N, ROWS, COLS, INNER, &alpha,
	    a_byte, CUDA_C_8I, 1, b_byte, CUDA_C_8I, B_LD, &beta, c, CUDA_C_32F,
	    C_LD) == CUBLAS_STATUS_INVALID_VALUE);
	struct gemm_case job = { handle, a_byte, b_byte, c, CUDA_C_8I };

	CHECK(typed_gemm(&job, NULL, &beta) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(typed_gemm(&job, &alpha, NULL) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(memcmp(c, initial, sizeof(initial)) == 0);
	job.handle = NULL;
	CHECK(typed_gemm(&job, &alpha, &beta) == CUBLAS_STATUS_NOT_INITIALIZED);
}

int
main(void)
{
	cublasHandle_t handle;
	cuComplex c[C_LD];

	CHECK(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	const struct gemm_case bytes = { handle, a_byte, b_byte, c, CUDA_C_8I };
	const struct gemm_case floats = { handle, a_float, b_float, c, CUDA_C_32F };

	check_arithmetic(&bytes);
	check_arithmetic(&floats);
	memcpy(c, initial, sizeof(c));
	check_invalid(handle, c);
	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(typed_gemm(&bytes, &alpha, &beta) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (EXIT_SUCCESS);
}
