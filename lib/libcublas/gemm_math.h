/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gemm_math.h - the arithmetic of one element of C = alpha op(A) op(B) +
 * beta C, written once for the host backend (compiled as C) and the device
 * kernels (compiled as CUDA C++).  The element types are read and written
 * by their bit patterns: a half and a bfloat16 are a 16-bit integer here,
 * converted with round to nearest even, so the host and the device round
 * the same way and neither needs the type headers of the other. The sum
 * uses FP64 for double matrices, INT32 for INT8 inputs, and FP32 for the
 * other real matrix types.
 * When alpha is zero the product is not read, and when beta is zero C is
 * not read.
 */
#ifndef CB_GEMM_MATH_H_
#define CB_GEMM_MATH_H_

#include <stdbool.h>
#include <stdint.h>

#include <cublas_v2.h>

#include "../cuda-native/sdk/include/cuComplex.h"

#ifdef __CUDACC__
#define CB_HD __host__ __device__
#else
#define CB_HD
#endif

/* The element types of a matrix. */
enum cb_dtype {
	CB_F32, CB_F16, CB_BF16, CB_F64, CB_C32, CB_I8, CB_I32, CB_C64,
	CB_C8I, CB_DTYPES
};

/* CUDA_C_8I stores signed real and imaginary bytes in that order. */
struct cb_c8i {
	int8_t real, imag;
};

/* The layout of the 16-bit and 32-bit floating point formats. */
#define CB_HALF_SIGN 0x8000u
#define CB_HALF_EXP_MASK 0x1fu
#define CB_HALF_EXP_SHIFT 10
#define CB_HALF_MANT_MASK 0x3ffu
#define CB_HALF_MANT_BITS 10
#define CB_HALF_EXP_BIAS 15
#define CB_HALF_EXP_INF 0x1f
#define CB_HALF_QUIET 0x200u
#define CB_F32_EXP_BIAS 127
#define CB_F32_MANT_BITS 23
#define CB_F32_EXP_MASK 0xffu
#define CB_F32_MANT_MASK 0x7fffffu
#define CB_F32_INF 0x7f800000u
#define CB_F32_IMPLICIT 0x800000u
#define CB_F32_QUIET 0x400000u
/* A half mantissa has 13 fewer bits than a float one. */
#define CB_MANT_SHIFT (CB_F32_MANT_BITS - CB_HALF_MANT_BITS)
/* The weight of the last place of a half subnormal: 2^-24. */
#define CB_HALF_SUBNORMAL_UNIT 5.9604644775390625e-8f
/* A float below this shift rounds to zero as a half. */
#define CB_HALF_MIN_SHIFT (-10)
#define CB_HALF_DENORM_SHIFT 14
#define CB_BF16_SHIFT 16
#define CB_BF16_ROUND 0x7fffu

static inline CB_HD float
cb_bits_to_float(uint32_t bits)
{
	float f;

	__builtin_memcpy(&f, &bits, sizeof(f));
	return (f);
}

static inline CB_HD uint32_t
cb_float_to_bits(float f)
{
	uint32_t bits;

	__builtin_memcpy(&bits, &f, sizeof(bits));
	return (bits);
}

static inline CB_HD float
cb_half_to_float(uint16_t h)
{
	uint32_t sign = ((uint32_t)h & CB_HALF_SIGN) << CB_BF16_SHIFT;
	uint32_t exp = ((uint32_t)h >> CB_HALF_EXP_SHIFT) & CB_HALF_EXP_MASK;
	uint32_t mant = (uint32_t)h & CB_HALF_MANT_MASK;
	float v;

	if (exp == CB_HALF_EXP_INF)
		return (cb_bits_to_float(sign | CB_F32_INF |
		    (mant << CB_MANT_SHIFT)));
	if (exp == 0) {
		v = (float)mant * CB_HALF_SUBNORMAL_UNIT;
		return (sign != 0 ? -v : v);
	}
	return (cb_bits_to_float(sign | ((exp + CB_F32_EXP_BIAS -
	    CB_HALF_EXP_BIAS) << CB_F32_MANT_BITS) | (mant << CB_MANT_SHIFT)));
}

/* The half nearest to a float, ties to even. */
static inline CB_HD uint16_t
cb_float_to_half(float f)
{
	uint32_t x = cb_float_to_bits(f);
	uint32_t sign = (x >> CB_BF16_SHIFT) & CB_HALF_SIGN;
	uint32_t exp = (x >> CB_F32_MANT_BITS) & CB_F32_EXP_MASK;
	uint32_t mant = x & CB_F32_MANT_MASK;
	int he = (int)exp - CB_F32_EXP_BIAS + CB_HALF_EXP_BIAS;
	uint32_t half, rest, halfway, shift;

	if (exp == CB_F32_EXP_MASK)
		return ((uint16_t)(sign | (CB_HALF_EXP_INF <<
		    CB_HALF_EXP_SHIFT) | (mant != 0 ? CB_HALF_QUIET |
		    (mant >> CB_MANT_SHIFT) : 0)));
	if (he >= CB_HALF_EXP_INF)
		return ((uint16_t)(sign | (CB_HALF_EXP_INF <<
		    CB_HALF_EXP_SHIFT)));
	if (he <= 0) {
		if (he < CB_HALF_MIN_SHIFT)
			return ((uint16_t)sign);
		mant |= CB_F32_IMPLICIT;
		shift = (uint32_t)(CB_HALF_DENORM_SHIFT - he);
		half = mant >> shift;
		rest = mant & ((1u << shift) - 1u);
		halfway = 1u << (shift - 1u);
		if (rest > halfway || (rest == halfway && (half & 1u) != 0))
			half++;
		return ((uint16_t)(sign | half));
	}
	half = mant >> CB_MANT_SHIFT;
	rest = mant & ((1u << CB_MANT_SHIFT) - 1u);
	halfway = 1u << (CB_MANT_SHIFT - 1u);
	if (rest > halfway || (rest == halfway && (half & 1u) != 0))
		half++;
	/* A carry out of the mantissa raises the exponent by itself. */
	return ((uint16_t)(sign + ((uint32_t)he << CB_HALF_EXP_SHIFT) + half));
}

static inline CB_HD float
cb_bf16_to_float(uint16_t b)
{
	return (cb_bits_to_float((uint32_t)b << CB_BF16_SHIFT));
}

/* The bfloat16 nearest to a float, ties to even; a NaN stays a NaN. */
static inline CB_HD uint16_t
cb_float_to_bf16(float f)
{
	uint32_t x = cb_float_to_bits(f);

	if ((x & ~(uint32_t)0x80000000u) > CB_F32_INF)
		return ((uint16_t)((x >> CB_BF16_SHIFT) | 0x40u));
	return ((uint16_t)((x + CB_BF16_ROUND + ((x >> CB_BF16_SHIFT) & 1u)) >>
	    CB_BF16_SHIFT));
}

static inline CB_HD float
cb_load(const void *p, int dt, long long i)
{
	if (dt == CB_F16)
		return (cb_half_to_float(((const uint16_t *)p)[i]));
	if (dt == CB_BF16)
		return (cb_bf16_to_float(((const uint16_t *)p)[i]));
	return (((const float *)p)[i]);
}

/* A scalar keeps its original precision and both complex components. */
union cb_gemm_scalar {
	cuDoubleComplex c64;
	double real;
	cuComplex c32;
	int32_t i32;
};

static inline CB_HD union cb_gemm_scalar
cb_load_scalar(const void *p, enum cb_dtype dtype)
{
	union cb_gemm_scalar value = {{0, 0}};

	if (dtype == CB_C32)
		value.c32 = *(const cuComplex *)p;
	else if (dtype == CB_C64)
		value.c64 = *(const cuDoubleComplex *)p;
	else if (dtype == CB_I32)
		value.i32 = *(const int32_t *)p;
	else
		value.real = dtype == CB_F64 ? *(const double *)p :
		    cb_load(p, dtype, 0);
	return (value);
}

static inline CB_HD void
cb_store(void *p, int dt, long long i, float v)
{
	if (dt == CB_F16)
		((uint16_t *)p)[i] = cb_float_to_half(v);
	else if (dt == CB_BF16)
		((uint16_t *)p)[i] = cb_float_to_bf16(v);
	else
		((float *)p)[i] = v;
}

/* The size in bytes of an element of the type. */
static inline CB_HD int
cb_dtype_size(int dt)
{
	if (dt == CB_C8I)
		return (sizeof(struct cb_c8i));
	if (dt == CB_C32)
		return (sizeof(cuComplex));
	if (dt == CB_C64)
		return (sizeof(cuDoubleComplex));
	if (dt == CB_F64)
		return (sizeof(double));
	if (dt == CB_I8)
		return (sizeof(int8_t));
	if (dt == CB_I32)
		return (sizeof(int32_t));
	return (dt == CB_F32 ? sizeof(float) : sizeof(uint16_t));
}

/* What one element needs to know about the product. */
struct cb_dims {
	cublasOperation_t ta, tb;
	int m, n, k;
	int lda, ldb, ldc;
	int adt, bdt, cdt;
	union cb_gemm_scalar alpha, beta;
};

/* The address of a logical (row, col) cell after applying the real
 * matrix operation. The underlying layout is column-major. */
static inline CB_HD long long
cb_op_index(int row, int col, int ld, cublasOperation_t op)
{
	if (op != CUBLAS_OP_N)
		return ((long long)col + (long long)row * ld);
	return ((long long)row + (long long)col * ld);
}

static inline CB_HD void
cb_gemm_cell_fp64(const struct cb_dims *d, const double *A, const double *B,
    double *C, int i, int j, long long at)
{
	double acc = 0.0, out;

	if (d->alpha.real != 0.0)
		for (int p = 0; p < d->k; p++)
			acc = __builtin_fma(A[cb_op_index(i, p, d->lda, d->ta)],
			    B[cb_op_index(p, j, d->ldb, d->tb)], acc);
	out = d->alpha.real * acc;
	if (d->beta.real != 0.0)
		out += d->beta.real * C[at];
	C[at] = out;
}

/* Keep the lower 32 bits without signed overflow in the accumulation. */
static inline CB_HD void
cb_gemm_cell_int8(const struct cb_dims *d, const int8_t *A, const int8_t *B,
    int32_t *C, int i, int j, long long at)
{
	uint32_t sum = 0, out;

	if (d->alpha.i32 != 0)
		for (int p = 0; p < d->k; p++) {
			int32_t x = A[cb_op_index(i, p, d->lda, d->ta)];
			int32_t y = B[cb_op_index(p, j, d->ldb, d->tb)];

			sum += (uint32_t)(x * y);
		}
	out = (uint32_t)d->alpha.i32 * sum;
	if (d->beta.i32 != 0)
		out += (uint32_t)d->beta.i32 * (uint32_t)C[at];
	__builtin_memcpy(C + at, &out, sizeof(out));
}

/* Both complex precisions use the same operation and accumulation order. */
static inline CB_HD cuComplex
cb_load_c32(const void *base, int dtype, long long i)
{
	if (dtype == CB_C8I) {
		struct cb_c8i pair;
		const unsigned char *bytes = (const unsigned char *)base;

		__builtin_memcpy(&pair, bytes + i * (long long)sizeof(pair), sizeof(pair));
		return ((cuComplex){ (float)pair.real, (float)pair.imag });
	}
	return (((const cuComplex *)base)[i]);
}

#define CB_LOAD_C64(base, dtype, i) (((const cuDoubleComplex *)(base))[i])

#define CB_DEFINE_COMPLEX_GEMM(field, type, fma_fn, load)                      \
static inline CB_HD bool                                                      \
cb_##field##_zero(type value)                                                 \
{                                                                             \
	return (value.x == 0 && value.y == 0);                                \
}                                                                             \
                                                                              \
static inline CB_HD type                                                      \
cb_##field##_product(type x, type y)                                          \
{                                                                             \
	const type product = {                                                \
		x.x * y.x - x.y * y.y,                                        \
		x.x * y.y + x.y * y.x                                         \
	};                                                                    \
                                                                              \
	return (product);                                                     \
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
		type sum = {0, 0};                                            \
                                                                              \
		for (int p = 0; p < d->k; p++) {                              \
			type x = load(A, d->adt,                            \
			    cb_op_index(i, p, d->lda, d->ta));              \
			type y = load(B, d->bdt,                            \
			    cb_op_index(p, j, d->ldb, d->tb));              \
                                                                              \
			if (d->ta == CUBLAS_OP_C)                             \
				x.y = -x.y;                                   \
			if (d->tb == CUBLAS_OP_C)                             \
				y.y = -y.y;                                   \
			sum.x = fma_fn(x.x, y.x, sum.x);                      \
			sum.x = fma_fn(-x.y, y.y, sum.x);                     \
			sum.y = fma_fn(x.x, y.y, sum.y);                      \
			sum.y = fma_fn(x.y, y.x, sum.y);                      \
		}                                                             \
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

CB_DEFINE_COMPLEX_GEMM(c32, cuComplex, __builtin_fmaf, cb_load_c32)
CB_DEFINE_COMPLEX_GEMM(c64, cuDoubleComplex, __builtin_fma, CB_LOAD_C64)
#undef CB_DEFINE_COMPLEX_GEMM
#undef CB_LOAD_C64

/* One element of C, in the validated precision. */
static inline CB_HD void
cb_gemm_cell(const struct cb_dims *d, const void *A, const void *B, void *C,
    int i, int j)
{
	long long at = cb_op_index(i, j, d->ldc, CUBLAS_OP_N);
	float alpha, beta;
	float acc = 0.0f, out;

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
	alpha = (float)d->alpha.real;
	beta = (float)d->beta.real;
	if (alpha != 0.0f)
		for (int p = 0; p < d->k; p++) {
			float x = cb_load(A, d->adt, cb_op_index(i, p, d->lda, d->ta));
			float y = cb_load(B, d->bdt, cb_op_index(p, j, d->ldb, d->tb));

			acc = __builtin_fmaf(x, y, acc);
		}
	out = alpha * acc;
	if (beta != 0.0f)
		out += beta * cb_load(C, d->cdt, at);
	cb_store(C, d->cdt, at, out);
}

#endif /* CB_GEMM_MATH_H_ */
