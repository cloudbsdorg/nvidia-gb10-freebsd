/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cb_gemm.h - the one request every GEMM entry point of the subset makes:
 * the wrappers genapi.awk writes fill it and a
 * single function, cb_gemm_run, answers it.  The arguments keep the types
 * of the reference: enums and sizes are ints, pointers are untyped.
 */
#ifndef CB_GEMM_H_
#define CB_GEMM_H_

#include <stdbool.h>
#include <cublas_v2.h>

/* How the matrices of a request are given. */
enum cb_form {
	CB_FORM_SINGLE,		/* one matrix each */
	CB_FORM_STRIDED,	/* batch members a fixed stride apart */
	CB_FORM_POINTERS	/* batch members named by pointer arrays */
};

struct cb_gemm {
	cublasHandle_t h;
	int form;
	int ex;			/* the extended forms: types and algorithm count */
	int typed_cgemmex;	/* fixed complex FP32 computation */
	bool three_multiply;
	cublasOperation_t ta, tb;
	int m, n, k, lda, ldb, ldc;
	int at, bt, ct, compute, algo, batch;
	long long sa, sb, sc;
	const void *alpha, *beta;
	const void *A, *B;
	void *C;
	const void *const *Aarr, *const *Barr;
	void *const *Carr;
};

/* Answer a request.  The library validates it and runs it on a backend. */
cublasStatus_t cb_gemm_run(const struct cb_gemm *g);

#endif /* CB_GEMM_H_ */
