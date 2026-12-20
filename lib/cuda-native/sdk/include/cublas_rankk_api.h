/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_RANKK_API_H_
#define CUBLAS_RANKK_API_H_

#include "cublas_v2.h"

#ifdef __cplusplus
extern "C" {
#endif

#define cublasSsyrk cublasSsyrk_v2
#define cublasDsyrk cublasDsyrk_v2

#define cublasCsyrk cublasCsyrk_v2
#define cublasZsyrk cublasZsyrk_v2

#define cublasCherk cublasCherk_v2
#define cublasZherk cublasZherk_v2

#define CUBLAS_DECLARE_RANKK(NAME, SCALE, TYPE)                            \
cublasStatus_t NAME(cublasHandle_t handle, cublasFillMode_t uplo,            \
    cublasOperation_t trans, int n, int k, const SCALE *alpha,              \
    const TYPE *A, int lda, const SCALE *beta, TYPE *C, int ldc)

CUBLAS_DECLARE_RANKK(cublasSsyrk_v2, float, float);
CUBLAS_DECLARE_RANKK(cublasDsyrk_v2, double, double);
CUBLAS_DECLARE_RANKK(cublasCsyrk_v2, cuComplex, cuComplex);
CUBLAS_DECLARE_RANKK(cublasZsyrk_v2, cuDoubleComplex, cuDoubleComplex);
CUBLAS_DECLARE_RANKK(cublasCherk_v2, float, cuComplex);
CUBLAS_DECLARE_RANKK(cublasZherk_v2, double, cuDoubleComplex);
#undef CUBLAS_DECLARE_RANKK

cublasStatus_t cublasCsyrkEx(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, int n, int k, const cuComplex *alpha,
    const void *A, cudaDataType_t Atype, int lda, const cuComplex *beta,
    void *C, cudaDataType_t Ctype, int ldc);

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_RANKK_API_H_ */
