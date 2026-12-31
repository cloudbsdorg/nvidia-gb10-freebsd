/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The calls of qwen4exp (the Qwen4-35B-A3B model of basalt) in their order, with the sizes of a file (tests/data/qwen4exp/sizes.txt, or the
 * path given), each one made through cublasGemmEx and through cublasLtMatmul with the algorithm of the heuristic, T,N, 16F or 16BF in, the
 * output 32F (or 16F, 16BF), alpha 1, beta 0.  Per row: the time of each (the best of the repeats), the throughput, and whether the two
 * give the same bits.  Plain program: runs on the host backend today, and as a row of the device kit on a card (CUBLAS_NATIVE_BACKEND).
 *
 *   qwen4exp_calls [SIZES_FILE]      (libcublas.so.13 and libcublasLt.so.13 linked or found by the loader)
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <cublasLt.h>
#include <cublas_v2.h>

/* Set when the sizes file says it is a stand-in: every result line then says so. */
static const char *standin = "";
/* MAX_FLOP in the environment: a row above it is not run (the host backend has no use for the large ones). */
static double max_flop;

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return ((double)t.tv_sec + (double)t.tv_nsec * 1e-9);
}

static cudaDataType
type_of(const char *name)
{
	if (strcmp(name, "16F") == 0)
		return (CUDA_R_16F);
	if (strcmp(name, "16BF") == 0)
		return (CUDA_R_16BF);
	if (strcmp(name, "32F") == 0)
		return (CUDA_R_32F);
	return ((cudaDataType)-1);
}

static size_t
size_of(cudaDataType t)
{
	return (t == CUDA_R_32F ? 4 : 2);
}

/* One row of the sizes file: the matrices, the descriptors and the algorithm of the heuristic. */
struct row {
	char name[64], in[16], out[16];
	int m, n, k, repeat, ws_mib, algo_n;
	cudaDataType ti, to;
	void *ws;
	void *A, *B, *C1, *C2;
	cublasLtMatmulDesc_t desc;
	cublasLtMatrixLayout_t la, lb, lc;
	cublasLtMatmulPreference_t pref;
	cublasLtMatmulAlgo_t algo;
};

/* The element of a 16-bit or 32-bit float matrix as a float (what the library's cell reads). */
static float
element(cudaDataType t, const void *p, size_t i)
{
	uint32_t bits;
	float v;

	if (t == CUDA_R_32F)
		return (((const float *)p)[i]);
	bits = (uint32_t)((const uint16_t *)p)[i];
	if (t == CUDA_R_16BF) {
		bits <<= 16;
		memcpy(&v, &bits, sizeof(v));
		return (v);
	}
	/* half: sign, 5-bit exponent (bias 15), 10-bit fraction */
	{
		uint32_t sign = (bits & 0x8000u) << 16, exp = (bits >> 10) & 0x1f, mant = bits & 0x3ffu;

		if (exp == 0) {
			v = (float)mant * 5.9604644775390625e-8f;
			return (sign ? -v : v);
		}
		bits = sign | ((exp + 127 - 15) << 23) | (mant << 13);
		memcpy(&v, &bits, sizeof(v));
		return (v);
	}
}

/* The reference of every output cell: ascending p, one fused multiply-add each, alpha 1, beta 0, T,N, column-major, 32F output only. */
static int
reference_differs(const struct row *r, const void *C)
{
	int bad = 0;

	if (r->to != CUDA_R_32F)
		return (0);
	for (int j = 0; j < r->n; j++)
		for (int i = 0; i < r->m; i++) {
			float acc = 0.0f, got = ((const float *)C)[(size_t)i + (size_t)j * (size_t)r->m];

			for (int p = 0; p < r->k; p++)
				acc = fmaf(element(r->ti, r->A, (size_t)p + (size_t)i * (size_t)r->k),
				    element(r->ti, r->B, (size_t)p + (size_t)j * (size_t)r->k), acc);
			bad += memcmp(&acc, &got, sizeof(acc)) != 0;
		}
	return (bad);
}

static int
row_open(struct row *r, cublasLtHandle_t lt)
{
	cublasLtMatmulHeuristicResult_t res;
	int returned = 0, op_t = CUBLAS_OP_T, op_n = CUBLAS_OP_N;
	size_t ws = (size_t)r->ws_mib << 20;
	cublasLtMatrixLayout_t hb, hc;

	r->ws = ws != 0 ? aligned_alloc(256, ws) : NULL;
	r->ti = type_of(r->in);
	r->to = type_of(r->out);
	r->A = calloc((size_t)r->k * r->m, size_of(r->ti));
	r->B = calloc((size_t)r->k * r->n, size_of(r->ti));
	r->C1 = calloc((size_t)r->m * r->n, size_of(r->to));
	r->C2 = calloc((size_t)r->m * r->n, size_of(r->to));
	for (size_t i = 0; i < (size_t)r->k * r->m * size_of(r->ti); i++)
		((unsigned char *)r->A)[i] = (unsigned char)(i * 7 + 3) & 0x3f;
	for (size_t i = 0; i < (size_t)r->k * r->n * size_of(r->ti); i++)
		((unsigned char *)r->B)[i] = (unsigned char)(i * 5 + 1) & 0x3f;
	cublasLtMatmulDescCreate(&r->desc, CUBLAS_COMPUTE_32F, CUDA_R_32F);
	cublasLtMatmulDescSetAttribute(r->desc, CUBLASLT_MATMUL_DESC_TRANSA, &op_t, sizeof(op_t));
	cublasLtMatmulDescSetAttribute(r->desc, CUBLASLT_MATMUL_DESC_TRANSB, &op_n, sizeof(op_n));
	cublasLtMatmulPreferenceCreate(&r->pref);
	cublasLtMatmulPreferenceSetAttribute(r->pref, CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES, &ws, sizeof(ws));
	cublasLtMatrixLayoutCreate(&r->la, r->ti, r->k, r->m, r->k);
	cublasLtMatrixLayoutCreate(&r->lb, r->ti, r->k, r->n, r->k);
	cublasLtMatrixLayoutCreate(&r->lc, r->to, r->m, r->n, r->m);
	/* the algorithm is asked for at the search width, then copied by value and run at the width of the row */
	cublasLtMatrixLayoutCreate(&hb, r->ti, r->k, r->algo_n, r->k);
	cublasLtMatrixLayoutCreate(&hc, r->to, r->m, r->algo_n, r->m);
	returned = 0;
	if (cublasLtMatmulAlgoGetHeuristic(lt, r->desc, r->la, hb, hc, hc, r->pref, 1, &res, &returned) == CUBLAS_STATUS_SUCCESS &&
	    returned >= 1)
		r->algo = res.algo;
	cublasLtMatrixLayoutDestroy(hb);
	cublasLtMatrixLayoutDestroy(hc);
	return (returned < 1);
}

static void
row_close(struct row *r)
{
	free(r->A); free(r->B); free(r->C1); free(r->C2); free(r->ws);
	cublasLtMatrixLayoutDestroy(r->la); cublasLtMatrixLayoutDestroy(r->lb); cublasLtMatrixLayoutDestroy(r->lc);
	cublasLtMatmulPreferenceDestroy(r->pref);
	cublasLtMatmulDescDestroy(r->desc);
}

/* The best of the repeats of each call; a call that fails counts as a failure of the row. */
static int
row_time(struct row *r, cublasHandle_t blas, cublasLtHandle_t lt, double *best_ex, double *best_lt)
{
	float alpha = 1.0f, beta = 0.0f;
	int bad = 0;

	*best_ex = *best_lt = 1e30;
	for (int i = 0; i < r->repeat; i++) {
		double t = now();

		bad += cublasGemmEx(blas, CUBLAS_OP_T, CUBLAS_OP_N, r->m, r->n, r->k, &alpha, r->A, r->ti, r->k, r->B, r->ti, r->k, &beta,
		    r->C1, r->to, r->m, CUBLAS_COMPUTE_32F, CUBLAS_GEMM_DEFAULT) != CUBLAS_STATUS_SUCCESS;
		t = now() - t;
		*best_ex = t < *best_ex ? t : *best_ex;
		t = now();
		bad += cublasLtMatmul(lt, r->desc, &alpha, r->A, r->la, r->B, r->lb, &beta, r->C2, r->lc, r->C2, r->lc, &r->algo, r->ws,
		    (size_t)r->ws_mib << 20, NULL) != CUBLAS_STATUS_SUCCESS;
		t = now() - t;
		*best_lt = t < *best_lt ? t : *best_lt;
	}
	return (bad);
}

/* One row: the two calls, the time of each and whether they give the same bits.  Returns the number of failures. */
static int
row_run(struct row *r, cublasHandle_t blas, cublasLtHandle_t lt, double *total_ex, double *total_lt)
{
	double best_ex, best_lt;
	int bad, same;

	if (max_flop > 0 && 2.0 * r->m * r->n * r->k > max_flop) {
		printf("%-16s skipped: %.3g flop is above MAX_FLOP\n", r->name, 2.0 * r->m * r->n * r->k);
		return (0);
	}
	if (row_open(r, lt) != 0) {
		printf("not ok - %s: no Lt algorithm\n", r->name);
		row_close(r);
		return (1);
	}
	bad = row_time(r, blas, lt, &best_ex, &best_lt);
	same = memcmp(r->C1, r->C2, (size_t)r->m * r->n * size_of(r->to)) == 0;
	bad += reference_differs(r, r->C1) + reference_differs(r, r->C2);
	printf("%-16s %-5s %-4s %6d %6d %6d %3d %12.6f %12.6f %9.3f %s\n", r->name, r->in, r->out, r->m, r->n, r->k, r->repeat, best_ex,
	    best_lt, 2.0 * r->m * r->n * r->k / (best_lt > 0 ? best_lt : 1e-9) * 1e-9, same ? "same" : "DIFFERENT");
	if (standin[0] != '\0')
		printf("     %s\n", standin);
	*total_ex += best_ex * r->repeat;
	*total_lt += best_lt * r->repeat;
	row_close(r);
	return (bad + !same);
}

int
main(int argc, char **argv)
{
	FILE *f = fopen(argc > 1 ? argv[1] : "tests/data/qwen4exp/sizes.txt", "r");
	char line[256];
	cublasHandle_t blas;
	cublasLtHandle_t lt;
	struct row r;
	int bad = 0, rows = 0;
	double total_ex = 0, total_lt = 0;

	if (getenv("MAX_FLOP") != NULL)
		max_flop = atof(getenv("MAX_FLOP"));

	if (f == NULL) {
		perror("sizes file");
		return (2);
	}
	if (cublasCreate_v2(&blas) != CUBLAS_STATUS_SUCCESS || cublasLtCreate(&lt) != CUBLAS_STATUS_SUCCESS) {
		printf("not ok - the handles\n");
		return (1);
	}
	printf("%-16s %-5s %-4s %6s %6s %6s %3s %12s %12s %9s %s\n", "call", "in", "out", "m", "n", "k", "x", "GemmEx s", "LtMatmul s", "GFLOP/s",
	    "bits");
	while (fgets(line, sizeof(line), f) != NULL) {
		if (strncmp(line, "# STAND-IN", 10) == 0)
			standin = "(sizes are a STAND-IN, not the model's)";
		r.ws_mib = 0;
		r.algo_n = 0;
		if (line[0] == '#' || sscanf(line, "%63s %15s %15s %d %d %d %d %d %d", r.name, r.in, r.out, &r.m, &r.n, &r.k, &r.repeat, &r.ws_mib,
		    &r.algo_n) < 7)
			continue;
		if (r.algo_n == 0)
			r.algo_n = r.n;
		bad += row_run(&r, blas, lt, &total_ex, &total_lt);
		rows++;
	}
	printf("%d rows; one step: GemmEx %.6f s, LtMatmul %.6f s; %s %s\n", rows, total_ex, total_lt, bad == 0 ? "ok" : "NOT OK", standin);
	return (bad != 0);
}
