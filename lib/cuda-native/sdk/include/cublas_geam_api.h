/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GEAM_API_H_
#define CUBLAS_GEAM_API_H_

#include "cublas_v2.h"

#ifdef __cplusplus
extern "C" {
#endif

cublasStatus_t cublasSgeam(cublasHandle_t handle, cublasOperation_t transa,
    cublasOperation_t transb, int m, int n, const float *alpha,
    const float *A, int lda, const float *beta, const float *B,
    int ldb, float *C, int ldc);

cublasStatus_t cublasDgeam(cublasHandle_t handle, cublasOperation_t transa,
    cublasOperation_t transb, int m, int n, const double *alpha,
    const double *A, int lda, const double *beta, const double *B,
    int ldb, double *C, int ldc);

cublasStatus_t cublasCgeam(cublasHandle_t handle, cublasOperation_t transa,
    cublasOperation_t transb, int m, int n, const cuComplex *alpha,
    const cuComplex *A, int lda, const cuComplex *beta, const cuComplex *B,
    int ldb, cuComplex *C, int ldc);

cublasStatus_t cublasZgeam(cublasHandle_t handle, cublasOperation_t transa,
    cublasOperation_t transb, int m, int n, const cuDoubleComplex *alpha,
    const cuDoubleComplex *A, int lda, const cuDoubleComplex *beta, const cuDoubleComplex *B,
    int ldb, cuDoubleComplex *C, int ldc);

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_GEAM_API_H_ */
