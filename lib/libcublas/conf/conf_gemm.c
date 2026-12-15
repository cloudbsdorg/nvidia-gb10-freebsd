/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The positive cases of cublas-conf: every GEMM entry point on the fixed
 * vectors against the CPU reference of conf_ref.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conf_gemm.h"

/* The sizes (m, n, k) of the fixed vectors: ones, odd sizes, a size that
 * is no multiple of a tile, a size past one tile, and an empty product. */
static const int dims[][3] = {
	{ 1, 1, 1 }, { 1, 5, 3 }, { 5, 1, 3 }, { 4, 4, 1 }, { 7, 5, 3 },
	{ 16, 16, 16 }, { 17, 33, 19 }, { 32, 8, 64 }, { 65, 3, 129 },
	{ 31, 31, 31 }, { 1, 1, 257 }, { 4, 3, 0 }
};
static const int dims_large[][3] = {
	{ 256, 256, 256 }, { 513, 129, 70 }, { 1024, 64, 1024 }
};
/* The values of alpha and beta; the first pair makes beta zero, so the
 * output starts as NaN and must not be read. */
static const double ab[][2] = {
	{ 1.0, 0.0 }, { 1.5, 0.5 }, { -0.75, 1.0 }, { 0.0, 0.5 }
};
#define NAB ((int)(sizeof(ab) / sizeof(ab[0])))
#define NDIMS ((int)(sizeof(dims) / sizeof(dims[0])))
#define NDIMS_LARGE ((int)(sizeof(dims_large) / sizeof(dims_large[0])))
/* The batch sizes of a batched form: one matrix, and three. */
static const int batch_sizes[] = { 1, 3 };
#define NBATCH_SIZES ((int)(sizeof(batch_sizes) / sizeof(batch_sizes[0])))
/* The padding rows of a leading dimension and the padding elements
 * between two strided matrices: the library must leave them alone. */
#define LD_PAD 3
#define STRIDE_PAD 7
/* The four forms of op(A) op(B). */
#define NOPS 4
#define PAD_PERIOD 3
#define SEED_BASE 0x1234u
#define SEED_STEP 7919u
#define ELEM_COUNT_SLACK 1

/* The type combinations of the extended entry points: A, B, C and the
 * compute type. */
typedef struct tycombo {
	conf_ty a, b, c;
	int compute16;
} tycombo;
static const tycombo combos_ex[] = {
	{ TY_F32, TY_F32, TY_F32, 0 }, { TY_F16, TY_F16, TY_F16, 0 },
	{ TY_F16, TY_F16, TY_F32, 0 }, { TY_BF16, TY_BF16, TY_BF16, 0 },
	{ TY_BF16, TY_BF16, TY_F32, 0 }, { TY_F16, TY_F16, TY_F16, 1 }
};
static const tycombo combo_sgemm = { TY_F32, TY_F32, TY_F32, 0 };

/* The geometry of the three matrices of a case. */
typedef struct geometry {
	mat_spec s[3];
	int lda, ldb, ldc;
} geometry;

static int
max1(int v)
{
	return (v > 1 ? v : 1);
}

static void
geometry_of(const gemm_case *gc, geometry *g)
{
	int rows_a = gc->ta == CUBLAS_OP_N ? gc->m : gc->k;
	int cols_a = gc->ta == CUBLAS_OP_N ? gc->k : gc->m;
	int rows_b = gc->tb == CUBLAS_OP_N ? gc->k : gc->n;
	int cols_b = gc->tb == CUBLAS_OP_N ? gc->n : gc->k;
	int batched = conf_entry_is_batched(gc->entry);

	g->lda = max1(rows_a) + gc->pad;
	g->ldb = max1(rows_b) + gc->pad;
	g->ldc = max1(gc->m) + gc->pad;
	g->s[0] = (mat_spec){ gc->at, rows_a, cols_a, g->lda,
	    batched ? (long long)g->lda * cols_a + STRIDE_PAD : 0,
	    gc->batch, 0 };
	g->s[1] = (mat_spec){ gc->bt, rows_b, cols_b, g->ldb,
	    batched ? (long long)g->ldb * cols_b + STRIDE_PAD : 0,
	    gc->batch, 0 };
	g->s[2] = (mat_spec){ gc->ct, gc->m, gc->n, g->ldc,
	    batched ? (long long)g->ldc * gc->n + STRIDE_PAD : 0,
	    gc->batch, gc->beta == 0 };
}

typedef struct problem {
	gemm_case gc;
	geometry g;
	mat m[3];
	conf_call call;
	float alpha32, beta32;
	uint16_t alpha16, beta16;
} problem;

static void
problem_build(const conf_ctx *ctx, problem *p, uint32_t seed)
{
	uint32_t state = seed;
	int ptrs = conf_entry_is_ptrs(p->gc.entry), i;

	geometry_of(&p->gc, &p->g);
	for (i = 0; i < 3; i++) {
		mat_make(&p->m[i], &p->g.s[i], &state);
		mat_upload(ctx, &p->m[i], p->gc.batch, ptrs);
	}
	p->alpha32 = (float)p->gc.alpha;
	p->beta32 = (float)p->gc.beta;
	p->alpha16 = (uint16_t)conf_encode(TY_F16, p->gc.alpha);
	p->beta16 = (uint16_t)conf_encode(TY_F16, p->gc.beta);
}

static void
problem_args(const conf_ctx *ctx, problem *p)
{
	const gemm_case *gc = &p->gc;
	conf_call *c = &p->call;

	memset(c, 0, sizeof(*c));
	c->entry = gc->entry;
	c->h = ctx->handle;
	c->ta = gc->ta;
	c->tb = gc->tb;
	c->m = gc->m;
	c->n = gc->n;
	c->k = gc->k;
	c->lda = p->g.lda;
	c->ldb = p->g.ldb;
	c->ldc = p->g.ldc;
	c->alpha = gc->compute16 ? (void *)&p->alpha16 : (void *)&p->alpha32;
	c->beta = gc->compute16 ? (void *)&p->beta16 : (void *)&p->beta32;
	c->A = p->m[0].dev[0];
	c->B = p->m[1].dev[0];
	c->C = p->m[2].dev[0];
	c->Aarr = p->m[0].devarr;
	c->Barr = p->m[1].devarr;
	c->Carr = p->m[2].devarr;
	c->at = conf_ty_cuda(gc->at);
	c->bt = conf_ty_cuda(gc->bt);
	c->ct = conf_ty_cuda(gc->ct);
	c->compute = gc->compute16 ? CUBLAS_COMPUTE_16F : CUBLAS_COMPUTE_32F;
	c->algo = CUBLAS_GEMM_DEFAULT_TENSOR_OP;
	c->sa = p->g.s[0].stride;
	c->sb = p->g.s[1].stride;
	c->sc = p->g.s[2].stride;
	c->batch = gc->batch;
}

/* Read the output back: one buffer, or one per batch member laid over the
 * initial bytes, so the padding between members is compared too. */
static unsigned char *
problem_read(const conf_ctx *ctx, const problem *p)
{
	const mat *c = &p->m[2];
	size_t csz = conf_ty_size(p->gc.ct);
	unsigned char *got = calloc(c->elems + ELEM_COUNT_SLACK, csz);
	size_t one = (size_t)c->ld * (size_t)c->cols;
	int i;

	if (got == NULL)
		abort();
	if (!conf_entry_is_ptrs(p->gc.entry)) {
		ctx->mem.get(got, c->dev[0], c->elems * csz);
		return (got);
	}
	memcpy(got, c->host, c->elems * csz);
	for (i = 0; i < p->gc.batch; i++)
		ctx->mem.get(got + (size_t)i * (size_t)c->stride * csz,
		    c->dev[i], one * csz);
	return (got);
}

static void
problem_release(const conf_ctx *ctx, problem *p)
{
	int i;

	for (i = 0; i < 3; i++) {
		mat_release(ctx, &p->m[i], p->gc.batch, conf_entry_is_ptrs(p->gc.entry));
		mat_free(&p->m[i]);
	}
}

/* Run one case and record it. */
static void
run_case(conf_ctx *ctx, const gemm_case *gc, uint32_t seed)
{
	problem p;
	const mat *const abc[3] = { &p.m[0], &p.m[1], &p.m[2] };
	unsigned char *got;
	char why[CONF_FIRST_LEN] = "";
	cublasStatus_t st;
	int right;

	p.gc = *gc;
	problem_build(ctx, &p, seed);
	problem_args(ctx, &p);
	st = conf_invoke(ctx, &p.call);
	ctx->mem.sync();
	got = problem_read(ctx, &p);
	if (st != CUBLAS_STATUS_SUCCESS)
		snprintf(why, sizeof(why), "status %s (%d)",
		    conf_status_name(st), (int)st);
	right = st == CUBLAS_STATUS_SUCCESS &&
	    gemm_verify(gc, abc, got, why, sizeof(why));
	conf_record(ctx, gc->entry, right,
	    "m=%d n=%d k=%d transA=%c transB=%c A=%s B=%s C=%s compute=%s "
	    "alpha=%.2g beta=%.2g batch=%d: %s", gc->m, gc->n, gc->k,
	    gc->ta == CUBLAS_OP_N ? 'N' : 'T', gc->tb == CUBLAS_OP_N ? 'N' : 'T',
	    conf_ty_name(gc->at), conf_ty_name(gc->bt), conf_ty_name(gc->ct),
	    gc->compute16 ? "16F" : "32F", gc->alpha, gc->beta, gc->batch, why);
	free(got);
	problem_release(ctx, &p);
}

/* The case of the sequence number, over one size, operation pair, type
 * combination and batch size. */
static void
case_fill(gemm_case *gc, const int *d, int op, const tycombo *tc, int seq,
    int pair_index)
{
	const double *pair = ab[pair_index];

	gc->ta = op & 1 ? CUBLAS_OP_T : CUBLAS_OP_N;
	gc->tb = op & 2 ? CUBLAS_OP_T : CUBLAS_OP_N;
	gc->m = d[0];
	gc->n = d[1];
	gc->k = d[2];
	gc->at = tc->a;
	gc->bt = tc->b;
	gc->ct = tc->c;
	gc->compute16 = tc->compute16;
	gc->alpha = pair[0];
	gc->beta = pair[1];
	gc->pad = (seq % PAD_PERIOD == 0) ? 0 : LD_PAD;
}

void
conf_run_gemm_positive(conf_ctx *ctx, int entry)
{
	int sgemm = entry == E_SGEMM || entry == E_SGEMM_BATCHED ||
	    entry == E_SGEMM_STRIDED;
	const tycombo *combos = sgemm ? &combo_sgemm : combos_ex;
	int ncombos = sgemm ? 1 : (int)(sizeof(combos_ex) / sizeof(combos_ex[0]));
	int nb = conf_entry_is_batched(entry) ? NBATCH_SIZES : 1;
	int total = NDIMS + (ctx->large ? NDIMS_LARGE : 0);
	int di, op, ci, bc, pi, seq = 0;

	for (di = 0; di < total; di++)
		for (op = 0; op < NOPS; op++)
			for (ci = 0; ci < ncombos; ci++)
				for (bc = 0; bc < nb; bc++)
					for (pi = 0; pi < NAB; pi++, seq++) {
						gemm_case gc;

						memset(&gc, 0, sizeof(gc));
						gc.entry = entry;
						gc.batch = batch_sizes[bc];
						case_fill(&gc, di < NDIMS ?
						    dims[di] : dims_large[di -
						    NDIMS], op, &combos[ci],
						    seq, pi);
						run_case(ctx, &gc, SEED_BASE +
						    (uint32_t)seq * SEED_STEP);
					}
}
