/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cublas_v2.h> - cuda-native libcublas (Track #2432).  The subset of the
 * cuBLAS API that ggml's CUDA backend calls, written from the public cuBLAS
 * reference: the handle and stream calls, the typed GEMM forms
 * and the extended GEMM forms with their strided and pointer-array batched
 * variants.  The numeric values are the ones the reference documents, so a
 * program built against this header links the same names.  An entry point
 * that is declared and not implemented answers CUBLAS_STATUS_NOT_SUPPORTED.
 *
 * Numbers a program can read: CUBLAS_VER_MAJOR, CUBLAS_VER_MINOR,
 * CUBLAS_VER_PATCH and CUBLAS_VERSION; cublasNativeGetVersion() returns the
 * same three numbers of this library, and the macro
 * CUBLAS_NATIVE_VERSION_STRING is their text.
 */
#ifndef CUBLAS_V2_H_
#define CUBLAS_V2_H_

#include <stddef.h>
#include <stdint.h>

#include <cuComplex.h>
#include <driver_types.h>
#include <library_types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CUBLAS_VER_MAJOR 13
#define CUBLAS_VER_MINOR 0
#define CUBLAS_VER_PATCH 0
#define CUBLAS_VER_BUILD 0
#define CUBLAS_VERSION (CUBLAS_VER_MAJOR * 10000 + CUBLAS_VER_MINOR * 100 + \
    CUBLAS_VER_PATCH)
#define CUBLAS_NATIVE_VERSION_STRING "13.0.0"

typedef enum cublasStatus_t {
	CUBLAS_STATUS_SUCCESS = 0,
	CUBLAS_STATUS_NOT_INITIALIZED = 1,
	CUBLAS_STATUS_ALLOC_FAILED = 3,
	CUBLAS_STATUS_INVALID_VALUE = 7,
	CUBLAS_STATUS_ARCH_MISMATCH = 8,
	CUBLAS_STATUS_MAPPING_ERROR = 11,
	CUBLAS_STATUS_EXECUTION_FAILED = 13,
	CUBLAS_STATUS_INTERNAL_ERROR = 14,
	CUBLAS_STATUS_NOT_SUPPORTED = 15,
	CUBLAS_STATUS_LICENSE_ERROR = 16
} cublasStatus_t;

typedef enum cublasOperation_t {
	CUBLAS_OP_N = 0,
	CUBLAS_OP_T = 1,
	CUBLAS_OP_C = 2,
	CUBLAS_OP_HERMITAN = 2,
	CUBLAS_OP_CONJG = 3
} cublasOperation_t;

typedef enum cublasFillMode_t {
	CUBLAS_FILL_MODE_LOWER = 0,
	CUBLAS_FILL_MODE_UPPER = 1,
	CUBLAS_FILL_MODE_FULL = 2
} cublasFillMode_t;

typedef enum cublasDiagType_t {
	CUBLAS_DIAG_NON_UNIT = 0,
	CUBLAS_DIAG_UNIT = 1
} cublasDiagType_t;

typedef enum cublasSideMode_t {
	CUBLAS_SIDE_LEFT = 0,
	CUBLAS_SIDE_RIGHT = 1
} cublasSideMode_t;

typedef enum cublasPointerMode_t {
	CUBLAS_POINTER_MODE_HOST = 0,
	CUBLAS_POINTER_MODE_DEVICE = 1
} cublasPointerMode_t;

typedef enum cublasMath_t {
	CUBLAS_DEFAULT_MATH = 0,
	CUBLAS_TENSOR_OP_MATH = 1,
	CUBLAS_PEDANTIC_MATH = 2,
	CUBLAS_TF32_TENSOR_OP_MATH = 3,
	CUBLAS_MATH_DISALLOW_REDUCED_PRECISION_REDUCTION = 16
} cublasMath_t;

typedef enum cublasComputeType_t {
	CUBLAS_COMPUTE_16F = 64,
	CUBLAS_COMPUTE_16F_PEDANTIC = 65,
	CUBLAS_COMPUTE_32F = 68,
	CUBLAS_COMPUTE_32F_PEDANTIC = 69,
	CUBLAS_COMPUTE_64F = 70,
	CUBLAS_COMPUTE_64F_PEDANTIC = 71,
	CUBLAS_COMPUTE_32I = 72,
	CUBLAS_COMPUTE_32I_PEDANTIC = 73,
	CUBLAS_COMPUTE_32F_FAST_16F = 74,
	CUBLAS_COMPUTE_32F_FAST_16BF = 75,
	CUBLAS_COMPUTE_32F_FAST_TF32 = 77
} cublasComputeType_t;

typedef enum cublasGemmAlgo_t {
	CUBLAS_GEMM_DEFAULT = -1,
	CUBLAS_GEMM_ALGO0 = 0,
	CUBLAS_GEMM_ALGO23 = 23,
	CUBLAS_GEMM_DEFAULT_TENSOR_OP = 99,
	CUBLAS_GEMM_ALGO0_TENSOR_OP = 100,
	CUBLAS_GEMM_ALGO15_TENSOR_OP = 115
} cublasGemmAlgo_t;

struct cublasContext;
typedef struct cublasContext *cublasHandle_t;

/* cuda_fp16.h defines the type for C++ clients that use numeric conversions.
 * These declarations also work in C, where the half values are opaque.
 */
typedef struct __half __half;

/* The names the headers of the reference map the unversioned names to. */
#define cublasCreate cublasCreate_v2
#define cublasDestroy cublasDestroy_v2
#define cublasGetPointerMode cublasGetPointerMode_v2
#define cublasSetPointerMode cublasSetPointerMode_v2
#define cublasGetStream cublasGetStream_v2
#define cublasSetStream cublasSetStream_v2
#define cublasSetWorkspace cublasSetWorkspace_v2
#define cublasSgemm cublasSgemm_v2
#define cublasDgemm cublasDgemm_v2
#define cublasCgemm cublasCgemm_v2
#define cublasZgemm cublasZgemm_v2
#define cublasSgemv cublasSgemv_v2
#define cublasDgemv cublasDgemv_v2
#define cublasCgemv cublasCgemv_v2
#define cublasZgemv cublasZgemv_v2
#define cublasIsamax cublasIsamax_v2
#define cublasIdamax cublasIdamax_v2
#define cublasSasum cublasSasum_v2
#define cublasDasum cublasDasum_v2
#define cublasSaxpy cublasSaxpy_v2
#define cublasDaxpy cublasDaxpy_v2
#define cublasScopy cublasScopy_v2
#define cublasDcopy cublasDcopy_v2
#define cublasSdot cublasSdot_v2
#define cublasDdot cublasDdot_v2
#define cublasCdotu cublasCdotu_v2
#define cublasCdotc cublasCdotc_v2
#define cublasZdotu cublasZdotu_v2
#define cublasZdotc cublasZdotc_v2
#define cublasSnrm2 cublasSnrm2_v2
#define cublasDnrm2 cublasDnrm2_v2
#define cublasSscal cublasSscal_v2
#define cublasDscal cublasDscal_v2
#define cublasStrsm cublasStrsm_v2
#define cublasDtrsm cublasDtrsm_v2
#define cublasCtrsm cublasCtrsm_v2
#define cublasZtrsm cublasZtrsm_v2
#define cublasGetVersion cublasGetVersion_v2

const char *cublasGetStatusString(cublasStatus_t status);
const char *cublasGetStatusName(cublasStatus_t status);
size_t cublasGetCudartVersion(void);
cublasStatus_t cublasCreate_v2(cublasHandle_t *handle);
cublasStatus_t cublasDestroy_v2(cublasHandle_t handle);
cublasStatus_t cublasGetVersion_v2(cublasHandle_t handle, int *version);
cublasStatus_t cublasGetProperty(libraryPropertyType type, int *value);
cublasStatus_t cublasGetStream_v2(cublasHandle_t handle, cudaStream_t *stream);
cublasStatus_t cublasSetStream_v2(cublasHandle_t handle,
    cudaStream_t stream);
cublasStatus_t cublasGetPointerMode_v2(cublasHandle_t handle,
    cublasPointerMode_t *mode);
cublasStatus_t cublasSetPointerMode_v2(cublasHandle_t handle,
    cublasPointerMode_t mode);
cublasStatus_t cublasGetMathMode(cublasHandle_t handle, cublasMath_t *mode);
cublasStatus_t cublasSetSmCountTarget(cublasHandle_t handle, int target);
cublasStatus_t cublasGetSmCountTarget(cublasHandle_t handle, int *target);
cublasStatus_t cublasSetMathMode(cublasHandle_t handle, cublasMath_t mode);
cublasStatus_t cublasSetWorkspace_v2(cublasHandle_t handle, void *workspace,
    size_t size);

/* This library's own release, as numbers (the text is
 * CUBLAS_NATIVE_VERSION_STRING). */
void cublasNativeGetVersion(int *major, int *minor, int *patch);

#define CUBLAS_DECLARE_TYPED_GEMM(TYPE, SINGLE, BATCHED, STRIDED)          \
cublasStatus_t SINGLE(cublasHandle_t handle, cublasOperation_t transa,     \
    cublasOperation_t transb, int m, int n, int k, const TYPE *alpha,      \
    const TYPE *A, int lda, const TYPE *B, int ldb, const TYPE *beta,      \
    TYPE *C, int ldc);                                                     \
cublasStatus_t BATCHED(cublasHandle_t handle, cublasOperation_t transa,    \
    cublasOperation_t transb, int m, int n, int k, const TYPE *alpha,      \
    const TYPE *const Aarray[], int lda, const TYPE *const Barray[], int ldb,\
    const TYPE *beta, TYPE *const Carray[], int ldc, int batchCount);      \
cublasStatus_t STRIDED(cublasHandle_t handle, cublasOperation_t transa,    \
    cublasOperation_t transb, int m, int n, int k, const TYPE *alpha,      \
    const TYPE *A, int lda, long long strideA, const TYPE *B, int ldb,     \
    long long strideB, const TYPE *beta, TYPE *C, int ldc,                 \
    long long strideC, int batchCount);

CUBLAS_DECLARE_TYPED_GEMM(float, cublasSgemm_v2, cublasSgemmBatched,
    cublasSgemmStridedBatched)
CUBLAS_DECLARE_TYPED_GEMM(__half, cublasHgemm, cublasHgemmBatched,
    cublasHgemmStridedBatched)
CUBLAS_DECLARE_TYPED_GEMM(double, cublasDgemm_v2, cublasDgemmBatched,
    cublasDgemmStridedBatched)
CUBLAS_DECLARE_TYPED_GEMM(cuComplex, cublasCgemm_v2, cublasCgemmBatched,
    cublasCgemmStridedBatched)
CUBLAS_DECLARE_TYPED_GEMM(cuDoubleComplex, cublasZgemm_v2, cublasZgemmBatched,
    cublasZgemmStridedBatched)
#undef CUBLAS_DECLARE_TYPED_GEMM

cublasStatus_t cublasGemmEx(cublasHandle_t handle, cublasOperation_t transa,
    cublasOperation_t transb, int m, int n, int k, const void *alpha,
    const void *A, cudaDataType Atype, int lda, const void *B,
    cudaDataType Btype, int ldb, const void *beta, void *C,
    cudaDataType Ctype, int ldc, cublasComputeType_t computeType,
    cublasGemmAlgo_t algo);
cublasStatus_t cublasGemmBatchedEx(cublasHandle_t handle,
    cublasOperation_t transa, cublasOperation_t transb, int m, int n, int k,
    const void *alpha, const void *const Aarray[], cudaDataType Atype,
    int lda, const void *const Barray[], cudaDataType Btype, int ldb,
    const void *beta, void *const Carray[], cudaDataType Ctype, int ldc,
    int batchCount, cublasComputeType_t computeType, cublasGemmAlgo_t algo);
cublasStatus_t cublasGemmStridedBatchedEx(cublasHandle_t handle,
    cublasOperation_t transa, cublasOperation_t transb, int m, int n, int k,
    const void *alpha, const void *A, cudaDataType Atype, int lda,
    long long strideA, const void *B, cudaDataType Btype, int ldb,
    long long strideB, const void *beta, void *C, cudaDataType Ctype,
    int ldc, long long strideC, int batchCount,
    cublasComputeType_t computeType, cublasGemmAlgo_t algo);

cublasStatus_t cublasGemmGroupedBatchedEx(cublasHandle_t handle,
    const cublasOperation_t transa_array[], const cublasOperation_t transb_array[],
    const int m_array[], const int n_array[], const int k_array[],
    const void *alpha_array, const void *const Aarray[], cudaDataType_t Atype,
    const int lda_array[], const void *const Barray[], cudaDataType_t Btype,
    const int ldb_array[], const void *beta_array, void *const Carray[],
    cudaDataType_t Ctype, const int ldc_array[], int group_count,
    const int group_size[], cublasComputeType_t computeType);

/* Declared, not implemented: they answer CUBLAS_STATUS_NOT_SUPPORTED. */
cublasStatus_t cublasStrsmBatched(cublasHandle_t handle,
    cublasSideMode_t side, cublasFillMode_t uplo, cublasOperation_t trans,
    cublasDiagType_t diag, int m, int n, const float *alpha,
    const float *const A[], int lda, float *const B[], int ldb,
    int batchCount);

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

cublasStatus_t cublasSgemvBatched(cublasHandle_t handle, cublasOperation_t trans,
    int m, int n, const float *alpha, const float *const Aarray[], int lda,
    const float *const xarray[], int incx, const float *beta,
    float *const yarray[], int incy, int batchCount);
cublasStatus_t cublasSgemvStridedBatched(cublasHandle_t handle,
    cublasOperation_t trans, int m, int n, const float *alpha, const float *A,
    int lda, long long strideA, const float *x, int incx, long long stridex,
    const float *beta, float *y, int incy, long long stridey, int batchCount);

cublasStatus_t cublasSetVector(int n, int elemSize, const void *x, int incx,
    void *y, int incy);
cublasStatus_t cublasGetVector(int n, int elemSize, const void *x, int incx,
    void *y, int incy);

cublasStatus_t cublasIsamax_v2(cublasHandle_t handle, int n, const float *x,
    int incx, int *result);
cublasStatus_t cublasIdamax_v2(cublasHandle_t handle, int n, const double *x,
    int incx, int *result);
cublasStatus_t cublasSasum_v2(cublasHandle_t handle, int n, const float *x,
    int incx, float *result);
cublasStatus_t cublasDasum_v2(cublasHandle_t handle, int n, const double *x,
    int incx, double *result);

cublasStatus_t cublasSaxpy_v2(cublasHandle_t handle, int n,
    const float *alpha, const float *x, int incx, float *y, int incy);
cublasStatus_t cublasDaxpy_v2(cublasHandle_t handle, int n,
    const double *alpha, const double *x, int incx, double *y, int incy);
cublasStatus_t cublasScopy_v2(cublasHandle_t handle, int n,
    const float *x, int incx, float *y, int incy);
cublasStatus_t cublasDcopy_v2(cublasHandle_t handle, int n,
    const double *x, int incx, double *y, int incy);

cublasStatus_t cublasSdot_v2(cublasHandle_t handle, int n, const float *x,
    int incx, const float *y, int incy, float *result);
cublasStatus_t cublasDdot_v2(cublasHandle_t handle, int n, const double *x,
    int incx, const double *y, int incy, double *result);
cublasStatus_t cublasCdotu_v2(cublasHandle_t handle, int n,
    const cuComplex *x, int incx, const cuComplex *y, int incy,
    cuComplex *result);
cublasStatus_t cublasCdotc_v2(cublasHandle_t handle, int n,
    const cuComplex *x, int incx, const cuComplex *y, int incy,
    cuComplex *result);
cublasStatus_t cublasZdotu_v2(cublasHandle_t handle, int n,
    const cuDoubleComplex *x, int incx, const cuDoubleComplex *y, int incy,
    cuDoubleComplex *result);
cublasStatus_t cublasZdotc_v2(cublasHandle_t handle, int n,
    const cuDoubleComplex *x, int incx, const cuDoubleComplex *y, int incy,
    cuDoubleComplex *result);
cublasStatus_t cublasSnrm2_v2(cublasHandle_t handle, int n, const float *x,
    int incx, float *result);
cublasStatus_t cublasDnrm2_v2(cublasHandle_t handle, int n, const double *x,
    int incx, double *result);

cublasStatus_t cublasSscal_v2(cublasHandle_t handle, int n, const float *alpha,
    float *x, int incx);
cublasStatus_t cublasDscal_v2(cublasHandle_t handle, int n, const double *alpha,
    double *x, int incx);

cublasStatus_t cublasAxpyEx(cublasHandle_t handle, int n, const void *alpha,
    cudaDataType_t alphaType, const void *x, cudaDataType_t xType, int incx,
    void *y, cudaDataType_t yType, int incy, cudaDataType_t executionType);
cublasStatus_t cublasDotEx(cublasHandle_t handle, int n, const void *x,
    cudaDataType_t xType, int incx, const void *y, cudaDataType_t yType, int incy,
    void *result, cudaDataType_t resultType, cudaDataType_t executionType);
cublasStatus_t cublasNrm2Ex(cublasHandle_t handle, int n, const void *x,
    cudaDataType_t xType, int incx, void *result, cudaDataType_t resultType,
    cudaDataType_t executionType);
cublasStatus_t cublasScalEx(cublasHandle_t handle, int n, const void *alpha,
    cudaDataType_t alphaType, void *x, cudaDataType_t xType, int incx,
    cudaDataType_t executionType);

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

#ifdef __cplusplus
}
#endif

#endif /* CUBLAS_V2_H_ */
