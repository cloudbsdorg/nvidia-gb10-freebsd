/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The matrices of the GEMM checks and the CPU reference.  The reference
 * sums every product in double precision.  The tolerance is the rounding an
 * entry point is allowed: the single precision accumulation (k + 2 steps of
 * 2^-24 on the sum of the absolute products) and one rounding to the type
 * of the output.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conf_gemm.h"

/* The error bound of the accumulation: steps of one unit roundoff of a
 * single precision float, with a margin of four. */
#define ACC_MARGIN 4.0
#define ACC_UNIT_EXP (-24)
/* A 16F compute type may accumulate in half precision. */
#define ACC_UNIT_EXP_HALF (-11)
/* The margin on the rounding of the output. */
#define OUT_MARGIN 1.01

/* The floors: half the smallest step of the type (2^-24 for a half, 2^-149
 * for a float, 2^-133 for a bfloat16), written as exponents.  A float floor
 * of 2^-140 is a margin over the subnormal range, which the vectors do not
 * reach. */
#define FLOOR_EXP_F32 (-140)
#define FLOOR_EXP_F16 (-25)
#define FLOOR_EXP_BF16 (-135)
#define BF16_UNIT_EXP (-8)

/* The unit roundoff of the output type and the smallest step of it, an
 * absolute floor under the tolerance. */
static double
unit_roundoff(conf_ty ty)
{
	return (ty == TY_F32 ? ldexp(1.0, ACC_UNIT_EXP) : ty == TY_F16 ?
	    ldexp(1.0, ACC_UNIT_EXP_HALF) : ldexp(1.0, BF16_UNIT_EXP));
}

static double
floor_step(conf_ty ty)
{
	return (ty == TY_F32 ? ldexp(1.0, FLOOR_EXP_F32) : ty == TY_F16 ?
	    ldexp(1.0, FLOOR_EXP_F16) : ldexp(1.0, FLOOR_EXP_BF16));
}

static size_t
mat_elems(const mat *m, int batch)
{
	size_t one = (size_t)m->ld * (size_t)m->cols;

	return (batch <= 1 || m->stride == 0 ? one :
	    (size_t)m->stride * (size_t)(batch - 1) + one);
}

/* Mark the m x n block of every batch member. */
static void
mat_mark(mat *m, int batch, int nan_block)
{
	size_t sz = conf_ty_size(m->ty), b, c, r;
	uint32_t nan = conf_nan_bits(m->ty);

	for (b = 0; b < (size_t)batch; b++)
		for (c = 0; c < (size_t)m->cols; c++)
			for (r = 0; r < (size_t)m->rows; r++) {
				size_t at = b * (size_t)m->stride + r +
				    c * (size_t)m->ld;

				m->mask[at] = 1;
				if (nan_block)
					memcpy(m->host + at * sz, &nan, sz);
			}
}

/* Fill a matrix from the generator; the padding rows get values too, so a
 * library that reads them gets a wrong answer. */
void
mat_make(mat *m, const mat_spec *s, uint32_t *state)
{
	size_t sz = conf_ty_size(s->ty), i;

	memset(m, 0, sizeof(*m));
	m->rows = s->rows;
	m->cols = s->cols;
	m->ld = s->ld;
	m->stride = s->stride;
	m->ty = s->ty;
	m->elems = mat_elems(m, s->batch);
	m->host = calloc(m->elems + 1, sz);
	m->mask = calloc(m->elems + 1, 1);
	if (m->host == NULL || m->mask == NULL)
		abort();
	for (i = 0; i < m->elems; i++) {
		uint32_t bits = conf_encode(s->ty, conf_value(state));

		memcpy(m->host + i * sz, &bits, sz);
	}
	mat_mark(m, s->batch, s->nan_block);
}

void
mat_free(mat *m)
{
	free(m->host);
	free(m->mask);
	m->host = m->mask = NULL;
}

static double
mat_at(const mat *m, size_t index)
{
	uint32_t bits = 0;

	memcpy(&bits, m->host + index * conf_ty_size(m->ty),
	    conf_ty_size(m->ty));
	return (conf_decode(m->ty, bits));
}

/* One element of op(X): column-major storage. */
static double
op_at(const mat *x, int trans, size_t base, int i, int p)
{
	size_t at = trans == CUBLAS_OP_N ? (size_t)i + (size_t)p * (size_t)x->ld :
	    (size_t)p + (size_t)i * (size_t)x->ld;

	return (mat_at(x, base + at));
}

/* Upload a matrix, one buffer or one per batch member. */
void
mat_upload(const conf_ctx *ctx, mat *x, int batch, int per_matrix)
{
	size_t sz = conf_ty_size(x->ty), one = (size_t)x->ld * (size_t)x->cols;
	void **table;
	int i;

	if (!per_matrix) {
		x->dev = calloc(1, sizeof(void *));
		x->dev[0] = ctx->mem.alloc(x->elems * sz + sz);
		ctx->mem.put(x->dev[0], x->host, x->elems * sz);
		return;
	}
	x->dev = calloc((size_t)batch, sizeof(void *));
	for (i = 0; i < batch; i++) {
		x->dev[i] = ctx->mem.alloc(one * sz + sz);
		ctx->mem.put(x->dev[i], x->host + (size_t)i *
		    (size_t)x->stride * sz, one * sz);
	}
	table = calloc((size_t)batch, sizeof(void *));
	memcpy(table, x->dev, (size_t)batch * sizeof(void *));
	x->devarr = ctx->mem.alloc((size_t)batch * sizeof(void *));
	ctx->mem.put(x->devarr, table, (size_t)batch * sizeof(void *));
	free(table);
}

void
mat_release(const conf_ctx *ctx, mat *x, int batch, int per_matrix)
{
	int i, n = per_matrix ? batch : 1;

	for (i = 0; i < n; i++)
		ctx->mem.release(x->dev[i]);
	if (x->devarr != NULL)
		ctx->mem.release(x->devarr);
	free(x->dev);
	x->dev = NULL;
	x->devarr = NULL;
}

/* Every element outside the blocks must be as it was. */
static int
verify_outside(const mat *c0, const unsigned char *got, conf_ty ty,
    char *why, size_t whylen)
{
	size_t csz = conf_ty_size(ty), at;

	for (at = 0; at < c0->elems; at++)
		if (c0->mask[at] == 0 && memcmp(got + at * csz,
		    c0->host + at * csz, csz) != 0) {
			snprintf(why, whylen,
			    "element %zu outside the block was written", at);
			return (0);
		}
	return (1);
}

typedef struct cell {
	double alpha, beta;
	int bi, i, j;
} cell;

/* The weight of the accumulation error, in units of the sum of the absolute
 * products: a single precision sum is bounded by k + 2 steps of its unit
 * roundoff; a half precision sum, which a 16F compute type allows, grows with
 * the square root of k (the errors of random data do not line up), so that a
 * library that skips the product is told from one that rounds in half. */
static double
accumulation_steps(const gemm_case *gc)
{
	if (gc->compute16)
		return (sqrt(gc->k + 2.0) * ldexp(1.0, ACC_UNIT_EXP_HALF));
	return ((gc->k + 2.0) * ldexp(1.0, ACC_UNIT_EXP));
}

/* One element of the output against the reference. */
static int
verify_cell(const gemm_case *gc, const mat *const abc[3], const cell *ce,
    const unsigned char *got, char *why, size_t whylen)
{
	const mat *a = abc[0], *b = abc[1], *c0 = abc[2];
	size_t ba = (size_t)ce->bi * (size_t)a->stride;
	size_t bb = (size_t)ce->bi * (size_t)b->stride;
	size_t idx = (size_t)ce->bi * (size_t)c0->stride + (size_t)ce->i +
	    (size_t)ce->j * (size_t)c0->ld;
	double acc = 0, sum = 0, ref, tol, v;
	double cold = ce->beta == 0 ? 0 : mat_at(c0, idx);
	size_t csz = conf_ty_size(gc->ct);
	uint32_t bits = 0;
	int p;

	for (p = 0; p < gc->k; p++) {
		double x = op_at(a, gc->ta, ba, ce->i, p);
		double y = op_at(b, gc->tb, bb, p, ce->j);

		acc += x * y;
		sum += fabs(x * y);
	}
	ref = ce->alpha * acc + ce->beta * cold;
	tol = ACC_MARGIN * accumulation_steps(gc) *
	    (fabs(ce->alpha) * sum + fabs(ce->beta * cold)) +
	    unit_roundoff(gc->ct) * fabs(ref) * OUT_MARGIN + floor_step(gc->ct);
	memcpy(&bits, got + idx * csz, csz);
	v = conf_decode(gc->ct, bits);
	if (fabs(v - ref) <= tol)
		return (1);
	snprintf(why, whylen, "batch %d (%d,%d): got %.9g want %.9g tol %.3g",
	    ce->bi, ce->i, ce->j, v, ref, tol);
	return (0);
}

int
gemm_verify(const gemm_case *gc, const mat *const abc[3],
    const unsigned char *got, char *why, size_t whylen)
{
	cell ce = { gc->alpha, gc->beta, 0, 0, 0 };

	if (gc->compute16) {
		ce.alpha = conf_decode(TY_F16, conf_encode(TY_F16, gc->alpha));
		ce.beta = conf_decode(TY_F16, conf_encode(TY_F16, gc->beta));
	}
	if (!verify_outside(abc[2], got, gc->ct, why, whylen))
		return (0);
	for (ce.bi = 0; ce.bi < gc->batch; ce.bi++)
		for (ce.j = 0; ce.j < gc->n; ce.j++)
			for (ce.i = 0; ce.i < gc->m; ce.i++)
				if (!verify_cell(gc, abc, &ce, got, why, whylen))
					return (0);
	return (1);
}
