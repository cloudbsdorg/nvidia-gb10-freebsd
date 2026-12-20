/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GER_API_H_
#define CUBLAS_GER_API_H_

#include "cublas_v2.h"

#ifdef __cplusplus
extern "C" {
#endif

#define cublasSger cublasSger_v2
#define cublasDger cublasDger_v2
#define cublasCgeru cublasCgeru_v2
#define cublasZgeru cublasZgeru_v2
#define cublasCgerc cublasCgerc_v2
#define cublasZgerc cublasZgerc_v2

#define CUBLAS_DECLARE_GER(NAME, TYPE)                                    \
cublasStatus_t NAME(cublasHandle_t handle, int m, int n, const TYPE *alpha, \
    const TYPE *x, int incx, const TYPE *y, int incy, TYPE *A, int lda)

CUBLAS_DECLARE_GER(cublasSger_v2, float);
CUBLAS_DECLARE_GER(cublasDger_v2, double);
CUBLAS_DECLARE_GER(cublasCgeru_v2, cuComplex);
CUBLAS_DECLARE_GER(cublasZgeru_v2, cuDoubleComplex);
CUBLAS_DECLARE_GER(cublasCgerc_v2, cuComplex);
CUBLAS_DECLARE_GER(cublasZgerc_v2, cuDoubleComplex);
#undef CUBLAS_DECLARE_GER

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_GER_API_H_ */
