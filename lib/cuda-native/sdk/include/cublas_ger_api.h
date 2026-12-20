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

#define CUBLAS_DECLARE_GER(NAME, TYPE)                                    \
cublasStatus_t NAME(cublasHandle_t handle, int m, int n, const TYPE *alpha, \
    const TYPE *x, int incx, const TYPE *y, int incy, TYPE *A, int lda)

CUBLAS_DECLARE_GER(cublasSger_v2, float);
CUBLAS_DECLARE_GER(cublasDger_v2, double);
#undef CUBLAS_DECLARE_GER

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_GER_API_H_ */
