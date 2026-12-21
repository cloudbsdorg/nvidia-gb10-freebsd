/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_TRMM_API_H_
#define CUBLAS_TRMM_API_H_

#include "cublas_v2.h"

#ifdef __cplusplus
extern "C" {
#endif

#define cublasStrmm cublasStrmm_v2
#define cublasDtrmm cublasDtrmm_v2
#define cublasCtrmm cublasCtrmm_v2
#define cublasZtrmm cublasZtrmm_v2

#define CUBLAS_DECLARE_TRMM(NAME, TYPE)                                  \
cublasStatus_t NAME(cublasHandle_t handle, cublasSideMode_t side,          \
    cublasFillMode_t uplo, cublasOperation_t trans, cublasDiagType_t diag, \
    int m, int n, const TYPE *alpha, const TYPE *A, int lda,              \
    const TYPE *B, int ldb, TYPE *C, int ldc)

CUBLAS_DECLARE_TRMM(cublasStrmm_v2, float);
CUBLAS_DECLARE_TRMM(cublasDtrmm_v2, double);
CUBLAS_DECLARE_TRMM(cublasCtrmm_v2, cuComplex);
CUBLAS_DECLARE_TRMM(cublasZtrmm_v2, cuDoubleComplex);
#undef CUBLAS_DECLARE_TRMM

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_TRMM_API_H_ */
