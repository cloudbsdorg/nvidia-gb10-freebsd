/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Native cuBLAS synchronous vector and column-major matrix transfers.
 */
#ifndef CUBLAS_TRANSFER_H_
#define CUBLAS_TRANSFER_H_

#include <cublas_v2.h>

#ifdef __cplusplus
extern "C" {
#endif

cublasStatus_t cublasSetVector(int n, int elemSize, const void *x, int incx,
    void *y, int incy);
cublasStatus_t cublasGetVector(int n, int elemSize, const void *x, int incx,
    void *y, int incy);

cublasStatus_t cublasSetMatrix(int rows, int cols, int elemSize,
    const void *A, int lda, void *B, int ldb);
cublasStatus_t cublasGetMatrix(int rows, int cols, int elemSize,
    const void *A, int lda, void *B, int ldb);

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_TRANSFER_H_ */
