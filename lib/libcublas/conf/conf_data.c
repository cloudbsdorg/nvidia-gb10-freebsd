/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The data of cublas-conf: the storage types of a matrix (their own
 * conversions, not the library's), the fixed vector generator, the record
 * of a case and the call of a GEMM entry point through the loaded library.
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "conf.h"

/* The bits of the types. */
#define HALF_MANT_BITS 10
#define HALF_EXP_BIAS 15
#define HALF_MIN_EXP (-14)
#define HALF_SUBNORMAL_SCALE 24
#define HALF_SIGN 0x8000u
#define HALF_NAN 0x7e00u
#define HALF_INF 0x7c00u
#define BF16_ROUND 0x7fffu
#define BF16_NAN 0x7fc0u
#define F32_NAN 0x7fc00000u
#define BITS_PER_HALF 16

size_t
conf_ty_size(conf_ty ty)
{
	return (ty == TY_F32 ? sizeof(float) : sizeof(uint16_t));
}

cudaDataType
conf_ty_cuda(conf_ty ty)
{
	switch (ty) {
	case TY_F16:
		return (CUDA_R_16F);
	case TY_BF16:
		return (CUDA_R_16BF);
	default:
		return (CUDA_R_32F);
	}
}

const char *
conf_ty_name(conf_ty ty)
{
	return (ty == TY_F32 ? "F32" : ty == TY_F16 ? "F16" : "BF16");
}

uint32_t
conf_nan_bits(conf_ty ty)
{
	return (ty == TY_F32 ? F32_NAN : ty == TY_F16 ? HALF_NAN : BF16_NAN);
}

/* The half precision value nearest to the number, ties to even. */
static uint32_t
encode_half(double value)
{
	uint32_t sign = 0;
	double mag = value;
	double scaled;
	int exp;
	uint32_t q;

	if (value != value)
		return (HALF_NAN);
	if (value < 0 || (value == 0 && signbit(value))) {
		sign = HALF_SIGN;
		mag = -value;
	}
	if (mag == 0)
		return (sign);
	if (mag >= 65520.0)
		return (sign | HALF_INF);
	(void)frexp(mag, &exp);
	exp -= 1;
	if (exp < HALF_MIN_EXP) {
		q = (uint32_t)nearbyint(ldexp(mag, HALF_SUBNORMAL_SCALE));
		return (sign | q);
	}
	scaled = ldexp(mag, HALF_MANT_BITS - exp);
	q = (uint32_t)nearbyint(scaled);
	if (q >= (2u << HALF_MANT_BITS)) {
		q >>= 1;
		exp += 1;
	}
	return (sign | ((uint32_t)(exp + HALF_EXP_BIAS) << HALF_MANT_BITS) |
	    (q - (1u << HALF_MANT_BITS)));
}

static double
decode_half(uint32_t bits)
{
	int exp = (int)((bits >> HALF_MANT_BITS) & 0x1f);
	uint32_t mant = bits & ((1u << HALF_MANT_BITS) - 1);
	double v;

	if (exp == 0x1f)
		v = mant != 0 ? (double)NAN : (double)INFINITY;
	else if (exp == 0)
		v = ldexp((double)mant, -HALF_SUBNORMAL_SCALE);
	else
		v = ldexp((double)(mant | (1u << HALF_MANT_BITS)),
		    exp - HALF_EXP_BIAS - HALF_MANT_BITS);
	return ((bits & HALF_SIGN) != 0 ? -v : v);
}

uint32_t
conf_encode(conf_ty ty, double value)
{
	float f = (float)value;
	uint32_t bits;

	if (ty == TY_F16)
		return (encode_half(value));
	memcpy(&bits, &f, sizeof(bits));
	if (ty == TY_BF16) {
		if (f != f)
			return (BF16_NAN);
		return ((bits + BF16_ROUND + ((bits >> BITS_PER_HALF) & 1u)) >>
		    BITS_PER_HALF);
	}
	return (bits);
}

double
conf_decode(conf_ty ty, uint32_t bits)
{
	float f;

	if (ty == TY_F16)
		return (decode_half(bits));
	if (ty == TY_BF16)
		bits <<= BITS_PER_HALF;
	memcpy(&f, &bits, sizeof(f));
	return ((double)f);
}

/* The generator: a linear congruential step (the constants of the
 * Numerical Recipes generator), so the vectors never change. */
#define LCG_MUL 1664525u
#define LCG_ADD 1013904223u
#define VALUE_RANGE 2001u
#define VALUE_HALF 1000
#define VALUE_SCALE 500.0
#define LCG_HIGH_SHIFT 8

uint32_t
conf_next(uint32_t *state)
{
	*state = *state * LCG_MUL + LCG_ADD;
	return (*state >> LCG_HIGH_SHIFT);
}

/* A number in [-2, 2] with three decimal digits. */
double
conf_value(uint32_t *state)
{
	return (((int)(conf_next(state) % VALUE_RANGE) - VALUE_HALF) /
	    VALUE_SCALE);
}

void
conf_record(conf_ctx *ctx, int entry, int ok, const char *fmt, ...)
{
	conf_entry *e = &ctx->entry[entry];
	va_list ap;

	if (ctx->only >= 0 && ctx->only != entry)
		return;
	e->cases++;
	if (ok) {
		e->passed++;
		return;
	}
	if (e->first[0] != '\0')
		return;
	va_start(ap, fmt);
	(void)vsnprintf(e->first, sizeof(e->first), fmt, ap);
	va_end(ap);
}

void
conf_expect(conf_ctx *ctx, int entry, cublasStatus_t got,
    cublasStatus_t want, const char *what)
{
	conf_record(ctx, entry, got == want, "%s: status %s (%d), want %s (%d)",
	    what, conf_status_name(got), (int)got, conf_status_name(want),
	    (int)want);
}

/* The calls of the six GEMM forms: written by genapi.awk from the
 * signatures of cublas_api.def, so the checker calls each entry point with
 * the types the reference gives it. */
#include "conf_calls.inc"

/* The call of a GEMM entry point: the library's own symbol, called with
 * the arguments of the case. */
cublasStatus_t
conf_invoke(const conf_ctx *ctx, const conf_call *c)
{
	void *fn = ctx->fn[c->entry];

	switch (c->entry) {
	case E_SGEMM:
		return (call_cublasSgemm_v2(fn, c));
	case E_SGEMM_BATCHED:
		return (call_cublasSgemmBatched(fn, c));
	case E_SGEMM_STRIDED:
		return (call_cublasSgemmStridedBatched(fn, c));
	case E_GEMMEX:
		return (call_cublasGemmEx(fn, c));
	case E_GEMMBATCHEDEX:
		return (call_cublasGemmBatchedEx(fn, c));
	case E_GEMMSTRIDEDEX:
		return (call_cublasGemmStridedBatchedEx(fn, c));
	default:
		return (CUBLAS_STATUS_INTERNAL_ERROR);
	}
}
