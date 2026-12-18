/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * conf_gemm.h - the matrices and the case of the GEMM checks, and the
 * reference that judges a result.
 */
#ifndef CUBLAS_CONF_GEMM_H_
#define CUBLAS_CONF_GEMM_H_

#include "conf.h"

/* One matrix as the checker holds it: the bytes the library gets, a mask of
 * the elements inside the m x n block of each batch member, and the device
 * copies. */
typedef struct mat {
	int rows, cols, ld;
	long long stride;	/* elements between two matrices */
	conf_ty ty;
	unsigned char *host;
	unsigned char *mask;	/* one per element: 1 inside the block */
	size_t elems;
	void **dev;		/* one buffer, or one per batch member */
	void *devarr;		/* the pointer array on the device */
} mat;

typedef struct mat_spec {
	conf_ty ty;
	int rows, cols, ld;
	long long stride;
	int batch;
	int nan_block;		/* the block starts as NaN */
} mat_spec;

typedef struct gemm_case {
	int entry, ta, tb, m, n, k, batch, compute16;
	conf_ty at, bt, ct;
	double alpha, beta;
	int pad;
} gemm_case;

void mat_make(mat *m, const mat_spec *s, uint32_t *state);
void mat_free(mat *m);
void mat_upload(const conf_ctx *ctx, mat *x, int batch, int per_matrix);
void mat_release(const conf_ctx *ctx, mat *x, int batch, int per_matrix);

/* Judge the output: 1 when it is right, else 0 and the reason. */
int gemm_verify(const gemm_case *gc, const mat *const abc[3],
    const unsigned char *got, char *why, size_t whylen);

#endif /* CUBLAS_CONF_GEMM_H_ */
