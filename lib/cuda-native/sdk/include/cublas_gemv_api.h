/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_CUBLAS_GEMV_API_H_
#define CUDA_NATIVE_CUBLAS_GEMV_API_H_

/* Included by cublas_v2.h after the cuBLAS types and linkage declarations. */
cublasStatus_t cublasSgemv_v2(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, const float *alpha, const float *A, int lda, const float *x,
    int incx, const float *beta, float *y, int incy);
cublasStatus_t cublasDgemv_v2(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, const double *alpha, const double *A, int lda, const double *x,
    int incx, const double *beta, double *y, int incy);
cublasStatus_t cublasCgemv_v2(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, const cuComplex *alpha, const cuComplex *A, int lda,
    const cuComplex *x, int incx, const cuComplex *beta, cuComplex *y, int incy);
cublasStatus_t cublasZgemv_v2(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, const cuDoubleComplex *alpha, const cuDoubleComplex *A,
    int lda, const cuDoubleComplex *x, int incx, const cuDoubleComplex *beta,
    cuDoubleComplex *y, int incy);

#define CUBLAS_DECLARE_BATCHED_GEMV(T, POINTERS, STRIDED) \
cublasStatus_t POINTERS(cublasHandle_t handle, cublasOperation_t trans, \
    int m, int n, const T *alpha, const T *const Aarray[], int lda, \
    const T *const xarray[], int incx, const T *beta, T *const yarray[], \
    int incy, int batchCount); \
cublasStatus_t STRIDED(cublasHandle_t handle, cublasOperation_t trans, \
    int m, int n, const T *alpha, const T *A, int lda, long long strideA, \
    const T *x, int incx, long long stridex, const T *beta, T *y, int incy, \
    long long stridey, int batchCount);

CUBLAS_DECLARE_BATCHED_GEMV(float, cublasSgemvBatched, cublasSgemvStridedBatched)
CUBLAS_DECLARE_BATCHED_GEMV(double, cublasDgemvBatched, cublasDgemvStridedBatched)
CUBLAS_DECLARE_BATCHED_GEMV(cuComplex, cublasCgemvBatched, cublasCgemvStridedBatched)
CUBLAS_DECLARE_BATCHED_GEMV(cuDoubleComplex, cublasZgemvBatched,
    cublasZgemvStridedBatched)
#undef CUBLAS_DECLARE_BATCHED_GEMV

#endif /* CUDA_NATIVE_CUBLAS_GEMV_API_H_ */
