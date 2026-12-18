/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gemm_math.h - the arithmetic of one element of C = alpha op(A) op(B) +
 * beta C, written once for the host backend (compiled as C) and the device
 * kernels (compiled as CUDA C++).  The element types are read and written
 * by their bit patterns: a half and a bfloat16 are a 16-bit integer here,
 * converted with round to nearest even, so the host and the device round
 * the same way and neither needs the type headers of the other.  The sum is
 * accumulated in a float, in order of k.  When alpha is zero the product is
 * not read (the BLAS rule), and when beta is zero C is not read.
 */
#ifndef CB_GEMM_MATH_H_
#define CB_GEMM_MATH_H_

#include <stdint.h>

#ifdef __CUDACC__
#define CB_HD __host__ __device__
#else
#define CB_HD
#endif

/* The element types of a matrix. */
enum cb_dtype { CB_F32, CB_F16, CB_BF16, CB_DTYPES };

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
	return (dt == CB_F32 ? (int)sizeof(float) : (int)sizeof(uint16_t));
}

/* What one element needs to know about the product. */
struct cb_dims {
	int ta, tb, m, n, k;
	int lda, ldb, ldc;
	int adt, bdt, cdt;
	float alpha, beta;
};

/* The element (i, j) of C.  op(A) is m by k and op(B) is k by n; both are
 * stored by columns; an operation other than N reads the transpose. */
static inline CB_HD void
cb_gemm_cell(const struct cb_dims *d, const void *A, const void *B, void *C,
    int i, int j)
{
	float acc = 0.0f, out;
	long long at = (long long)i + (long long)j * d->ldc;
	int p;

	if (d->alpha != 0.0f)
		for (p = 0; p < d->k; p++) {
			float x = cb_load(A, d->adt, d->ta == 0 ?
			    (long long)i + (long long)p * d->lda :
			    (long long)p + (long long)i * d->lda);
			float y = cb_load(B, d->bdt, d->tb == 0 ?
			    (long long)p + (long long)j * d->ldb :
			    (long long)j + (long long)p * d->ldb);

			acc = __builtin_fmaf(x, y, acc);
		}
	out = d->alpha * acc;
	if (d->beta != 0.0f)
		out += d->beta * cb_load(C, d->cdt, at);
	cb_store(C, d->cdt, at, out);
}

#endif /* CB_GEMM_MATH_H_ */
