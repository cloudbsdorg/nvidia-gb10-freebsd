/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fake_cublas.c - a deliberately simple cuBLAS subset on host memory, the
 * library cublas-conf is proven against.  Unmutated it is correct (it sums
 * in double and rounds once with the compiler's own half and bfloat16
 * types); the environment variable FAKE_MUTANT=N plants one fault, so each
 * check of the checker can be seen to fail.  It shares no code with
 * libcublas or with the checker.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <cublasLt.h>
#include <cublas_v2.h>

#include "cb_gemm.h"
#include "cublas_api_args.h"

enum mutant {
	M_NONE, M_IGNORE_BETA, M_SWAP_A, M_LDB_AS_LDC, M_WRITE_PAD,
	M_ACCEPT_NEG, M_ACCEPT_TYPE, M_READ_C_AT_BETA0, M_BATCH_STRIDE,
	M_STATUS_TEXT, M_REFUSED_OK, M_DESTROY_NULL_OK, M_IGNORE_ALPHA,
	M_ROUND_TWICE, M_LD_NOT_CHECKED, M_VERSION, M_VERSION_MINOR,
	M_HALF_ACC, M_SKIP_16F
};

static int
mutant(void)
{
	const char *e = getenv("FAKE_MUTANT");

	return (e == NULL ? 0 : atoi(e));
}

struct cublasContext {
	int live;
};

static double
load(int type, const void *p, long long i)
{
	switch (type) {
	case CUDA_R_16F:
		return ((double)((const _Float16 *)p)[i]);
	case CUDA_R_16BF:
		return ((double)(float)((const __bf16 *)p)[i]);
	default:
		return ((double)((const float *)p)[i]);
	}
}

static void
store(int type, void *p, long long i, double v)
{
	switch (type) {
	case CUDA_R_16F:
		((_Float16 *)p)[i] = (_Float16)(float)v;
		break;
	case CUDA_R_16BF:
		((__bf16 *)p)[i] = (__bf16)(float)v;
		break;
	default:
		((float *)p)[i] = (float)v;
	}
}

static int
supported(int t)
{
	return (t == CUDA_R_32F || t == CUDA_R_16F || t == CUDA_R_16BF);
}

static int
valid_op(int op)
{
	return (op == CUBLAS_OP_N || op == CUBLAS_OP_T || op == CUBLAS_OP_C);
}

static int max1(int v) { return (v > 1 ? v : 1); }

static int
elem_bytes(int type)
{
	return (type == CUDA_R_32F ? 4 : 2);
}

/* One alpha or beta: a half when the compute type is 16F, else a float. */
static double
scalar(const void *p, int compute)
{
	return (compute == CUBLAS_COMPUTE_16F ? (double)*(const _Float16 *)p :
	    (double)*(const float *)p);
}

/* The element (i, j) of the product, the faults applied. */
static double
element(const struct cb_gemm *g, const void *A, const void *B, int i, int j)
{
	int mu = mutant(), p;
	int ta = mu == M_SWAP_A ? (g->ta == CUBLAS_OP_N ? CUBLAS_OP_T :
	    CUBLAS_OP_N) : g->ta;
	int ldb = mu == M_LDB_AS_LDC ? g->ldc : g->ldb;
	double acc = 0;

	for (p = 0; p < g->k; p++) {
		double x = load(g->at, A, ta == CUBLAS_OP_N ?
		    i + (long long)p * g->lda : p + (long long)i * g->lda);
		double y = load(g->bt, B, g->tb == CUBLAS_OP_N ?
		    p + (long long)j * ldb : j + (long long)p * ldb);

		acc += x * y;
		if (mu == M_HALF_ACC && g->compute == CUBLAS_COMPUTE_16F)
			acc = (double)(_Float16)(float)acc;
	}
	if (mu == M_SKIP_16F && g->compute == CUBLAS_COMPUTE_16F)
		acc = 0;
	return (acc);
}

/* One matrix product; the pointers are those of one batch member. */
static void
product(const struct cb_gemm *g, const void *A, const void *B, void *C)
{
	int i, j, mu = mutant();
	double alpha = scalar(g->alpha, g->compute);
	double beta = scalar(g->beta, g->compute);

	for (j = 0; j < g->n; j++)
		for (i = 0; i < g->m; i++) {
			double old = 0, v;

			if (beta != 0 || mu == M_READ_C_AT_BETA0)
				old = load(g->ct, C, i + (long long)j * g->ldc);
			if (mu == M_IGNORE_BETA)
				old = 0;
			v = (mu == M_IGNORE_ALPHA ? 1.0 : alpha) *
			    element(g, A, B, i, j) + beta * old;
			if (mu == M_ROUND_TWICE)
				v = (double)(_Float16)(float)v;
			store(g->ct, C, i + (long long)j * g->ldc, v);
		}
	if (mu == M_WRITE_PAD && g->m > 0 && g->n > 0 && g->ldc > g->m)
		store(g->ct, C, g->m, 99.0);
}

/* The checks of the extended forms: the algorithm, then the types. */
static cublasStatus_t
check_ex(const struct cb_gemm *g, int mu)
{
	if (g->compute != CUBLAS_COMPUTE_32F && g->compute != CUBLAS_COMPUTE_16F &&
	    mu != M_ACCEPT_TYPE)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	if (g->algo != CUBLAS_GEMM_DEFAULT &&
	    g->algo != CUBLAS_GEMM_DEFAULT_TENSOR_OP)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if ((mu != M_ACCEPT_TYPE && (!supported(g->at) || !supported(g->bt) ||
	    !supported(g->ct))) || g->at != g->bt)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	if (g->compute == CUBLAS_COMPUTE_16F &&
	    (g->at != CUDA_R_16F || g->ct != CUDA_R_16F))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	return (CUBLAS_STATUS_SUCCESS);
}

/* The sizes, the operations and the leading dimensions. */
static cublasStatus_t
check_shape(const struct cb_gemm *g, int mu)
{
	int ka = g->ta == CUBLAS_OP_N ? g->m : g->k;
	int kb = g->tb == CUBLAS_OP_N ? g->k : g->n;

	if (mu != M_ACCEPT_NEG && (g->m < 0 || g->n < 0 || g->k < 0 ||
	    g->batch < 0))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (!valid_op(g->ta) || !valid_op(g->tb))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (mu != M_LD_NOT_CHECKED && (g->lda < max1(ka) || g->ldb < max1(kb) ||
	    g->ldc < max1(g->m)))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (CUBLAS_STATUS_SUCCESS);
}

/* The checks every form shares; a status when the call stops here. */
static cublasStatus_t
check_gemm(const struct cb_gemm *g, int mu)
{
	if (g->h == NULL || !g->h->live)
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (g->ex && check_ex(g, mu) != CUBLAS_STATUS_SUCCESS)
		return (check_ex(g, mu));
	if (g->alpha == NULL || g->beta == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (check_shape(g, mu));
}

/* Whether the pointers a request names are there. */
static int
pointers_ok(const struct cb_gemm *g)
{
	int ptrs = g->form == CB_FORM_POINTERS;

	if (ptrs && g->batch > 0 && (g->Aarr == NULL || g->Barr == NULL ||
	    g->Carr == NULL))
		return (0);
	if (!ptrs && (g->C == NULL || (g->k > 0 && (g->A == NULL ||
	    g->B == NULL))))
		return (0);
	return (1);
}

cublasStatus_t
cb_gemm_run(const struct cb_gemm *g)
{
	int mu = mutant(), b;
	cublasStatus_t st = check_gemm(g, mu);

	if (st != CUBLAS_STATUS_SUCCESS)
		return (st);
	if (g->m <= 0 || g->n <= 0 || g->batch <= 0)
		return (CUBLAS_STATUS_SUCCESS);
	if (!pointers_ok(g))
		return (CUBLAS_STATUS_INVALID_VALUE);
	for (b = 0; b < g->batch; b++) {
		long long step = mu == M_BATCH_STRIDE && b > 0 ? 0 : b;
		int ptrs = g->form == CB_FORM_POINTERS;

		product(g, ptrs ? g->Aarr[b] : (const char *)g->A +
		    step * g->sa * elem_bytes(g->at),
		    ptrs ? g->Barr[b] : (const char *)g->B +
		    step * g->sb * elem_bytes(g->bt),
		    ptrs ? g->Carr[b] : (char *)g->C +
		    step * g->sc * elem_bytes(g->ct));
	}
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasCreate_v2(cublasHandle_t *h)
{
	if (h == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*h = calloc(1, sizeof(**h));
	(*h)->live = 1;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasDestroy_v2(cublasHandle_t h)
{
	if (h == NULL)
		return (mutant() == M_DESTROY_NULL_OK ? CUBLAS_STATUS_SUCCESS :
		    CUBLAS_STATUS_NOT_INITIALIZED);
	free(h);
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasGetVersion_v2(cublasHandle_t h, int *v)
{
	if (h == NULL)
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (v == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);
	*v = mutant() == M_VERSION ? 120000 : mutant() == M_VERSION_MINOR ?
	    CUBLAS_VERSION + 105 : CUBLAS_VERSION;
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasSetStream_v2(cublasHandle_t h, cudaStream_t s)
{
	(void)s;
	return (h == NULL ? CUBLAS_STATUS_NOT_INITIALIZED :
	    CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cublasSetMathMode(cublasHandle_t h, cublasMath_t mode)
{
	if (h == NULL)
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	return (mode == 0 || mode == 1 || mode == 2 || mode == 3 ?
	    CUBLAS_STATUS_SUCCESS : CUBLAS_STATUS_INVALID_VALUE);
}

cublasStatus_t
cublasSetWorkspace_v2(cublasHandle_t h, void *p, size_t size)
{
	if (h == NULL)
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	return (p == NULL && size != 0 ? CUBLAS_STATUS_INVALID_VALUE :
	    CUBLAS_STATUS_SUCCESS);
}

const char *
cublasGetStatusString(cublasStatus_t s)
{
	switch (s) {
	case CUBLAS_STATUS_SUCCESS: return (mutant() == M_STATUS_TEXT ?
	    "success" : "CUBLAS_STATUS_SUCCESS");
	case CUBLAS_STATUS_NOT_INITIALIZED: return ("CUBLAS_STATUS_NOT_INITIALIZED");
	case CUBLAS_STATUS_ALLOC_FAILED: return ("CUBLAS_STATUS_ALLOC_FAILED");
	case CUBLAS_STATUS_INVALID_VALUE: return ("CUBLAS_STATUS_INVALID_VALUE");
	case CUBLAS_STATUS_ARCH_MISMATCH: return ("CUBLAS_STATUS_ARCH_MISMATCH");
	case CUBLAS_STATUS_MAPPING_ERROR: return ("CUBLAS_STATUS_MAPPING_ERROR");
	case CUBLAS_STATUS_EXECUTION_FAILED: return ("CUBLAS_STATUS_EXECUTION_FAILED");
	case CUBLAS_STATUS_INTERNAL_ERROR: return ("CUBLAS_STATUS_INTERNAL_ERROR");
	case CUBLAS_STATUS_NOT_SUPPORTED: return ("CUBLAS_STATUS_NOT_SUPPORTED");
	case CUBLAS_STATUS_LICENSE_ERROR: return ("CUBLAS_STATUS_LICENSE_ERROR");
	}
	return ("unknown cublas status");
}

cublasStatus_t
cb_impl_cublasStrsmBatched(const struct cb_args_cublasStrsmBatched *a)
{
	if (a->handle == NULL)
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	return (mutant() == M_REFUSED_OK ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_NOT_SUPPORTED);
}

/* The checker fixture links the generated ABI, with these calls refused. */
#define FAKE_WIDE_UNSUPPORTED(name)                                         \
cublasStatus_t cb_impl_ ## name(const struct cb_args_ ## name *args)        \
{                                                                           \
	(void)args;                                                         \
	return (CUBLAS_STATUS_NOT_SUPPORTED);                               \
}

FAKE_WIDE_UNSUPPORTED(cublasGemmGroupedBatchedEx)
FAKE_WIDE_UNSUPPORTED(cublasSgemv_v2)
FAKE_WIDE_UNSUPPORTED(cublasDgemv_v2)
FAKE_WIDE_UNSUPPORTED(cublasCgemv_v2)
FAKE_WIDE_UNSUPPORTED(cublasZgemv_v2)
FAKE_WIDE_UNSUPPORTED(cublasSgemvBatched)
FAKE_WIDE_UNSUPPORTED(cublasDgemvBatched)
FAKE_WIDE_UNSUPPORTED(cublasCgemvBatched)
FAKE_WIDE_UNSUPPORTED(cublasZgemvBatched)
FAKE_WIDE_UNSUPPORTED(cublasSgemvStridedBatched)
FAKE_WIDE_UNSUPPORTED(cublasDgemvStridedBatched)
FAKE_WIDE_UNSUPPORTED(cublasCgemvStridedBatched)
FAKE_WIDE_UNSUPPORTED(cublasZgemvStridedBatched)
FAKE_WIDE_UNSUPPORTED(cublasAxpyEx)
FAKE_WIDE_UNSUPPORTED(cublasDotEx)
FAKE_WIDE_UNSUPPORTED(cublasDotcEx)
FAKE_WIDE_UNSUPPORTED(cublasStrsm_v2)
FAKE_WIDE_UNSUPPORTED(cublasDtrsm_v2)
FAKE_WIDE_UNSUPPORTED(cublasCtrsm_v2)
FAKE_WIDE_UNSUPPORTED(cublasZtrsm_v2)
FAKE_WIDE_UNSUPPORTED(cublasStrsv_v2)
FAKE_WIDE_UNSUPPORTED(cublasDtrsv_v2)
FAKE_WIDE_UNSUPPORTED(cublasCtrsv_v2)
FAKE_WIDE_UNSUPPORTED(cublasZtrsv_v2)
FAKE_WIDE_UNSUPPORTED(cublasDtrsmBatched)
FAKE_WIDE_UNSUPPORTED(cublasCtrsmBatched)
FAKE_WIDE_UNSUPPORTED(cublasZtrsmBatched)
FAKE_WIDE_UNSUPPORTED(cublasSgetrsBatched)
FAKE_WIDE_UNSUPPORTED(cublasDgetrsBatched)
FAKE_WIDE_UNSUPPORTED(cublasCgetrsBatched)
FAKE_WIDE_UNSUPPORTED(cublasZgetrsBatched)
FAKE_WIDE_UNSUPPORTED(cublasSgetriBatched)
FAKE_WIDE_UNSUPPORTED(cublasDgetriBatched)
FAKE_WIDE_UNSUPPORTED(cublasCgetriBatched)
FAKE_WIDE_UNSUPPORTED(cublasZgetriBatched)
FAKE_WIDE_UNSUPPORTED(cublasSgelsBatched)
FAKE_WIDE_UNSUPPORTED(cublasDgelsBatched)
FAKE_WIDE_UNSUPPORTED(cublasCgelsBatched)
FAKE_WIDE_UNSUPPORTED(cublasZgelsBatched)
FAKE_WIDE_UNSUPPORTED(cublasSger_v2)
FAKE_WIDE_UNSUPPORTED(cublasDger_v2)
FAKE_WIDE_UNSUPPORTED(cublasSdgmm)
FAKE_WIDE_UNSUPPORTED(cublasDdgmm)
FAKE_WIDE_UNSUPPORTED(cublasCdgmm)
FAKE_WIDE_UNSUPPORTED(cublasZdgmm)
FAKE_WIDE_UNSUPPORTED(cublasSgeam)
FAKE_WIDE_UNSUPPORTED(cublasDgeam)
FAKE_WIDE_UNSUPPORTED(cublasCgeam)
FAKE_WIDE_UNSUPPORTED(cublasZgeam)
#undef FAKE_WIDE_UNSUPPORTED
