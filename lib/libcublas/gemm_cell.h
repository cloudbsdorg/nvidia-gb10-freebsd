/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_GEMM_CELL_H_
#define CB_GEMM_CELL_H_

#include "gemm_math.h"

static inline CB_HD cuDoubleComplex
cb_load_c64(const void *base, int dtype, long long i)
{
	(void)dtype;
	return (((const cuDoubleComplex *)base)[i]);
}

/* The Gauss dot accumulates two like-component products and one product
 * of sums. Subtract both like-component terms from that third term to
 * recover the imaginary part. Both paths keep their precision's order. */
#define CB_DEFINE_COMPLEX_GEMM(field, type, real, fma_fn, load)               \
static inline CB_HD type                                                      \
cb_##field##_operand(const void *data, int dtype, int i, int j, int ld,       \
    cublasOperation_t op)                                                     \
{                                                                             \
	type value = load(data, dtype, cb_op_index(i, j, ld, op));            \
                                                                              \
	if (op == CUBLAS_OP_C)                                                \
		value.y = -value.y;                                           \
	return (value);                                                       \
}                                                                             \
                                                                              \
static inline CB_HD type                                                      \
cb_##field##_dot(const struct cb_dims *d, const void *A, const void *B,       \
    int i, int j)                                                             \
{                                                                             \
	type sum = {0, 0};                                                    \
                                                                              \
	for (int p = 0; p < d->k; p++) {                                      \
		const type x = cb_##field##_operand(A, d->adt,                \
		    i, p, d->lda, d->ta);                                     \
		const type y = cb_##field##_operand(B, d->bdt,                \
		    p, j, d->ldb, d->tb);                                     \
                                                                              \
		sum.x = fma_fn(x.x, y.x, sum.x);                              \
		sum.x = fma_fn(-x.y, y.y, sum.x);                             \
		sum.y = fma_fn(x.x, y.y, sum.y);                              \
		sum.y = fma_fn(x.y, y.x, sum.y);                              \
	}                                                                     \
	return (sum);                                                         \
}                                                                             \
                                                                              \
static inline CB_HD type                                                      \
cb_##field##_dot_3m(const struct cb_dims *d, const void *A, const void *B,    \
    int i, int j)                                                             \
{                                                                             \
	real real_real = 0, imag_imag = 0, combined = 0;                      \
                                                                              \
	for (int p = 0; p < d->k; p++) {                                      \
		const type x = cb_##field##_operand(A, d->adt,                \
		    i, p, d->lda, d->ta);                                     \
		const type y = cb_##field##_operand(B, d->bdt,                \
		    p, j, d->ldb, d->tb);                                     \
                                                                              \
		real_real = fma_fn(x.x, y.x, real_real);                      \
		imag_imag = fma_fn(x.y, y.y, imag_imag);                      \
		combined = fma_fn(x.x + x.y, y.x + y.y, combined);            \
	}                                                                     \
	const type sum = {real_real - imag_imag,                              \
	    (combined - real_real) - imag_imag};                              \
                                                                              \
	return (sum);                                                         \
}                                                                             \
                                                                              \
static inline CB_HD void                                                      \
cb_gemm_cell_##field(const struct cb_dims *d, const void *A, const void *B,   \
    type *C, int i, int j, long long at)                                      \
{                                                                             \
	const type alpha = d->alpha.field, beta = d->beta.field;              \
	type out = {0, 0};                                                    \
                                                                              \
	if (d->k > 0 && !cb_##field##_zero(alpha)) {                          \
		const type sum = d->three_multiply ?                          \
		    cb_##field##_dot_3m(d, A, B, i, j) :                      \
		    cb_##field##_dot(d, A, B, i, j);                          \
                                                                              \
		out = cb_##field##_product(alpha, sum);                       \
	}                                                                     \
	if (!cb_##field##_zero(beta)) {                                       \
		const type addend = cb_##field##_product(beta, C[at]);        \
                                                                              \
		out.x += addend.x;                                            \
		out.y += addend.y;                                            \
	}                                                                     \
	C[at] = out;                                                          \
}

CB_DEFINE_COMPLEX_GEMM(c32, cuComplex, float, __builtin_fmaf, cb_load_c32)
CB_DEFINE_COMPLEX_GEMM(c64, cuDoubleComplex, double, __builtin_fma, cb_load_c64)
#undef CB_DEFINE_COMPLEX_GEMM

/* The product of one real cell, the single place where the order of the sum is fixed: the products in ascending p, one fused
 * multiply-add each, in single precision, whatever the element types (32F, 16F, 16BF), the width, the cut or the caller (cublasGemmEx,
 * cublasLtMatmul): the same cell has the same bits. */
static inline CB_HD float
cb_gemm_dot_real(const struct cb_dims *d, const void *A, const void *B, int i, int j)
{
	float acc = 0.0f;

	for (int p = 0; p < d->k; p++) {
		float x = cb_load(A, d->adt, cb_op_index(i, p, d->lda, d->ta));
		float y = cb_load(B, d->bdt, cb_op_index(p, j, d->ldb, d->tb));

		acc = __builtin_fmaf(x, y, acc);
	}
	return (acc);
}

/* The matrices of one real cell: C is read and D is written (the same buffer, or two). */
struct cb_operands {
	const void *a, *b, *c;
	void *d;
};

/* One real cell: D = alpha * (A B) + beta * C, with C read at cat and D written at dat; the type of C and D is d->cdt. */
static inline CB_HD void
cb_gemm_cell_real(const struct cb_dims *d, const struct cb_operands *m, int i, int j, long long cat, long long dat)
{
	const float alpha = (float)d->alpha.real, beta = (float)d->beta.real;
	float acc = 0.0f, out;

	if (alpha != 0.0f)
		acc = cb_gemm_dot_real(d, m->a, m->b, i, j);
	out = alpha * acc;
	if (beta != 0.0f)
		out += beta * cb_load(m->c, d->cdt, cat);
	cb_store(m->d, d->cdt, dat, out);
}

/* One element of C, in the validated precision. */
static inline CB_HD void
cb_gemm_cell(const struct cb_dims *d, const void *A, const void *B, void *C,
    int i, int j)
{
	long long at = cb_op_index(i, j, d->ldc, CUBLAS_OP_N);

	if (d->adt == CB_C32 || d->adt == CB_C8I) {
		cb_gemm_cell_c32(d, A, B, (cuComplex *)C, i, j, at);
		return;
	}
	if (d->adt == CB_C64) {
		cb_gemm_cell_c64(d, A, B, (cuDoubleComplex *)C, i, j, at);
		return;
	}
	if (d->adt == CB_F64) {
		cb_gemm_cell_fp64(d, (const double *)A, (const double *)B,
		    (double *)C, i, j, at);
		return;
	}
	if (d->adt == CB_I8) {
		cb_gemm_cell_int8(d, (const int8_t *)A, (const int8_t *)B,
		    (int32_t *)C, i, j, at);
		return;
	}
	struct cb_operands m = { A, B, C, C };

	cb_gemm_cell_real(d, &m, i, j, at, at);
}

#endif
