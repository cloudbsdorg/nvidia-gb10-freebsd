/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_SOLVER_API_H_
#define CUBLAS_SOLVER_API_H_

#include "cublas_v2.h"

#ifdef __cplusplus
extern "C" {
#endif

cublasStatus_t cublasStrsm_v2(cublasHandle_t handle, cublasSideMode_t side,
    cublasFillMode_t uplo, cublasOperation_t trans, cublasDiagType_t diag,
    int m, int n, const float *alpha, const float *A, int lda, float *B, int ldb);
cublasStatus_t cublasDtrsm_v2(cublasHandle_t handle, cublasSideMode_t side,
    cublasFillMode_t uplo, cublasOperation_t trans, cublasDiagType_t diag,
    int m, int n, const double *alpha, const double *A, int lda,
    double *B, int ldb);

cublasStatus_t cublasCtrsm_v2(cublasHandle_t handle, cublasSideMode_t side,
    cublasFillMode_t uplo, cublasOperation_t trans, cublasDiagType_t diag,
    int m, int n, const cuComplex *alpha, const cuComplex *A, int lda,
    cuComplex *B, int ldb);

cublasStatus_t cublasZtrsm_v2(cublasHandle_t handle, cublasSideMode_t side,
    cublasFillMode_t uplo, cublasOperation_t trans, cublasDiagType_t diag,
    int m, int n, const cuDoubleComplex *alpha, const cuDoubleComplex *A,
    int lda, cuDoubleComplex *B, int ldb);

cublasStatus_t cublasStrsv_v2(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, cublasDiagType_t diag, int n, const float *A,
    int lda, float *x, int incx);
cublasStatus_t cublasDtrsv_v2(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, cublasDiagType_t diag, int n, const double *A,
    int lda, double *x, int incx);
cublasStatus_t cublasCtrsv_v2(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, cublasDiagType_t diag, int n, const cuComplex *A,
    int lda, cuComplex *x, int incx);
cublasStatus_t cublasZtrsv_v2(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, cublasDiagType_t diag, int n, const cuDoubleComplex *A,
    int lda, cuDoubleComplex *x, int incx);

/*
 * x := op(A) * x, with trans selecting A, its transpose, or its conjugate
 * transpose. uplo identifies the stored triangle. With diag equal to
 * CUBLAS_DIAG_UNIT, the diagonal is implicit. Keep x disjoint from the stored
 * coefficients used by the operation.
 */
cublasStatus_t cublasStrmv_v2(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, cublasDiagType_t diag, int n, const float *A,
    int lda, float *x, int incx);
cublasStatus_t cublasDtrmv_v2(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, cublasDiagType_t diag, int n, const double *A,
    int lda, double *x, int incx);
cublasStatus_t cublasCtrmv_v2(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, cublasDiagType_t diag, int n, const cuComplex *A,
    int lda, cuComplex *x, int incx);
cublasStatus_t cublasZtrmv_v2(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t trans, cublasDiagType_t diag, int n, const cuDoubleComplex *A,
    int lda, cuDoubleComplex *x, int incx);

cublasStatus_t cublasDtrsmBatched(cublasHandle_t handle, cublasSideMode_t side,
    cublasFillMode_t uplo, cublasOperation_t trans, cublasDiagType_t diag,
    int m, int n, const double *alpha, const double *const A[], int lda,
    double *const B[], int ldb, int batchCount);
cublasStatus_t cublasCtrsmBatched(cublasHandle_t handle, cublasSideMode_t side,
    cublasFillMode_t uplo, cublasOperation_t trans, cublasDiagType_t diag,
    int m, int n, const cuComplex *alpha, const cuComplex *const A[], int lda,
    cuComplex *const B[], int ldb, int batchCount);
cublasStatus_t cublasZtrsmBatched(cublasHandle_t handle, cublasSideMode_t side,
    cublasFillMode_t uplo, cublasOperation_t trans, cublasDiagType_t diag,
    int m, int n, const cuDoubleComplex *alpha,
    const cuDoubleComplex *const Aarray[], int lda,
    cuDoubleComplex *const Barray[], int ldb, int batchCount);

cublasStatus_t cublasSgetrfBatched(cublasHandle_t handle, int n,
    float *const Aarray[], int lda, int *PivotArray, int *infoArray,
    int batchSize);
cublasStatus_t cublasDgetrfBatched(cublasHandle_t handle, int n,
    double *const Aarray[], int lda, int *PivotArray, int *infoArray,
    int batchSize);
cublasStatus_t cublasCgetrfBatched(cublasHandle_t handle, int n,
    cuComplex *const Aarray[], int lda, int *PivotArray, int *infoArray,
    int batchSize);

cublasStatus_t cublasZgetrfBatched(cublasHandle_t handle, int n,
    cuDoubleComplex *const Aarray[], int lda, int *PivotArray, int *infoArray,
    int batchSize);

cublasStatus_t cublasSgetrsBatched(cublasHandle_t handle, cublasOperation_t trans,
    int n, int nrhs, const float *const Aarray[], int lda, const int *devIpiv,
    float *const Barray[], int ldb, int *info, int batchSize);
cublasStatus_t cublasDgetrsBatched(cublasHandle_t handle, cublasOperation_t trans,
    int n, int nrhs, const double *const Aarray[], int lda, const int *devIpiv,
    double *const Barray[], int ldb, int *info, int batchSize);
cublasStatus_t cublasCgetrsBatched(cublasHandle_t handle, cublasOperation_t trans,
    int n, int nrhs, const cuComplex *const Aarray[], int lda, const int *devIpiv,
    cuComplex *const Barray[], int ldb, int *info, int batchSize);
cublasStatus_t cublasZgetrsBatched(cublasHandle_t handle, cublasOperation_t trans,
    int n, int nrhs, const cuDoubleComplex *const Aarray[], int lda,
    const int *devIpiv, cuDoubleComplex *const Barray[], int ldb, int *info,
    int batchSize);

cublasStatus_t cublasSgetriBatched(cublasHandle_t handle, int n,
    const float *const Aarray[], int lda, const int *PivotArray,
    float *const Carray[], int ldc, int *infoArray, int batchSize);
cublasStatus_t cublasDgetriBatched(cublasHandle_t handle, int n,
    const double *const Aarray[], int lda, const int *PivotArray,
    double *const Carray[], int ldc, int *infoArray, int batchSize);
cublasStatus_t cublasCgetriBatched(cublasHandle_t handle, int n,
    const cuComplex *const Aarray[], int lda, const int *PivotArray,
    cuComplex *const Carray[], int ldc, int *infoArray, int batchSize);
cublasStatus_t cublasZgetriBatched(cublasHandle_t handle, int n,
    const cuDoubleComplex *const Aarray[], int lda, const int *PivotArray,
    cuDoubleComplex *const Carray[], int ldc, int *infoArray, int batchSize);

cublasStatus_t cublasSmatinvBatched(cublasHandle_t handle, int n,
    const float *const A[], int lda, float *const Ainv[],
    int lda_inv, int *info, int batchSize);
cublasStatus_t cublasDmatinvBatched(cublasHandle_t handle, int n,
    const double *const A[], int lda, double *const Ainv[],
    int lda_inv, int *info, int batchSize);
cublasStatus_t cublasCmatinvBatched(cublasHandle_t handle, int n,
    const cuComplex *const A[], int lda, cuComplex *const Ainv[],
    int lda_inv, int *info, int batchSize);
cublasStatus_t cublasZmatinvBatched(cublasHandle_t handle, int n,
    const cuDoubleComplex *const A[], int lda, cuDoubleComplex *const Ainv[],
    int lda_inv, int *info, int batchSize);

cublasStatus_t cublasSgeqrfBatched(cublasHandle_t handle, int m, int n,
    float *const Aarray[], int lda, float *const TauArray[],
    int *info, int batchSize);
cublasStatus_t cublasDgeqrfBatched(cublasHandle_t handle, int m, int n,
    double *const Aarray[], int lda, double *const TauArray[],
    int *info, int batchSize);
cublasStatus_t cublasCgeqrfBatched(cublasHandle_t handle, int m, int n,
    cuComplex *const Aarray[], int lda, cuComplex *const TauArray[],
    int *info, int batchSize);
cublasStatus_t cublasZgeqrfBatched(cublasHandle_t handle, int m, int n,
    cuDoubleComplex *const Aarray[], int lda, cuDoubleComplex *const TauArray[],
    int *info, int batchSize);

cublasStatus_t cublasSgelsBatched(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, int nrhs, float *const Aarray[], int lda,
    float *const Carray[], int ldc, int *info, int *devInfoArray,
    int batchSize);
cublasStatus_t cublasDgelsBatched(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, int nrhs, double *const Aarray[], int lda,
    double *const Carray[], int ldc, int *info, int *devInfoArray,
    int batchSize);
cublasStatus_t cublasCgelsBatched(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, int nrhs, cuComplex *const Aarray[], int lda,
    cuComplex *const Carray[], int ldc, int *info, int *devInfoArray,
    int batchSize);
cublasStatus_t cublasZgelsBatched(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, int nrhs, cuDoubleComplex *const Aarray[], int lda,
    cuDoubleComplex *const Carray[], int ldc, int *info, int *devInfoArray,
    int batchSize);

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_SOLVER_API_H_ */
