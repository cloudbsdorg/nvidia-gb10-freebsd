/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp8/soft.h> - cuda-native SDK (Track #2433).  The software
 * conversions of the 8-bit formats: a binary64 value to a code and a code to
 * a binary32 value, exact, in integer arithmetic on the bit patterns.  The
 * host path of every conversion is these two functions; the device path uses
 * them below sm_89 and for the modes PTX has no instruction for.
 *
 * encode: the value is rounded once, to nearest, ties to the even code (the
 * even code is the even mantissa, so this is IEEE 754 round-to-nearest-even).
 * Every source the API converts (half, bfloat16, float) widens to binary64
 * exactly, so one encode serves them all and nothing rounds twice.  The
 * rounded value is then tested against the finite range:
 *   - __NV_SATFINITE gives the largest finite value of the input's sign for
 *     anything beyond it, infinities included;
 *   - __NV_NOSAT gives the format's non-finite result: the NaN code of e4m3
 *     (it has no infinity), the infinity of e5m2; the sign is kept.
 * A NaN input gives CANONICAL_NAN in both modes.  A value too small for the
 * smallest subnormal rounds to a zero that keeps the sign.
 *
 * decode: a finite code gives its value exactly (every value of both formats
 * is a binary32 value); a NaN code gives a quiet NaN with the code's sign; the
 * infinity of e5m2 gives an infinity.
 */
#ifndef CUDA_NATIVE_FP8_SOFT_H_
#define CUDA_NATIVE_FP8_SOFT_H_

#include "types.h"

namespace cuda_native {
namespace fp8 {

__host__ __device__ __forceinline__ float float_from_bits(unsigned int u)
{
	return __builtin_bit_cast(float, u);
}

__host__ __device__ __forceinline__ unsigned long long double_bits(double d)
{
	return __builtin_bit_cast(unsigned long long, d);
}

/* overflow_code: the result for a magnitude beyond the finite range. */
__host__ __device__ __forceinline__ unsigned int overflow_code(
    const format &f, unsigned int sign, __nv_saturation_t sat)
{
	return sign | (sat == __NV_SATFINITE ? f.max_code : f.top_code);
}

/* encode_double: the code of v in the interpretation, in the saturation mode. */
__host__ __device__ __forceinline__ unsigned int encode_double(double v,
    __nv_saturation_t sat, __nv_fp8_interpretation_t interp)
{
	const format f = format_of(interp);
	const unsigned long long bits = double_bits(v);
	const unsigned int sign = (unsigned int)(bits >> F64_SIGN_SHIFT) ?
	    SIGN_BIT : 0u;
	const unsigned long long frac =
	    bits & ((1ull << F64_MAN_BITS) - 1ull);
	const unsigned int bexp =
	    (unsigned int)(bits >> F64_MAN_BITS) & F64_EXP_MASK;
	const int emin = 1 - f.bias;
	const unsigned long long hidden = 1ull << F64_MAN_BITS;
	unsigned long long q, rem, half;
	unsigned int code, shift;
	int e;

	if (bexp == F64_EXP_MASK)
		return frac != 0ull ? CANONICAL_NAN :
		    overflow_code(f, sign, sat);
	/* A zero, and a binary64 subnormal (far below the smallest code):
	 * zero, with the sign. */
	if (bexp == 0u)
		return sign;
	e = (int)bexp - F64_EXP_BIAS;
	shift = F64_MAN_BITS - f.man_bits;
	if (e < emin)
		shift += (unsigned int)(emin - e);
	/* Beyond 2^54 the whole significand is below half a unit: zero. */
	if (shift >= F64_MAN_BITS + 2u)
		return sign;
	q = (hidden | frac) >> shift;
	rem = (hidden | frac) & ((1ull << shift) - 1ull);
	half = 1ull << (shift - 1u);
	if (rem > half || (rem == half && (q & 1ull) != 0ull))
		q++;
	/* A normal code adds the carry of q into the exponent field; a
	 * subnormal code is q itself (a carry makes the smallest normal). */
	if (e >= emin)
		code = ((unsigned int)(e + f.bias) << f.man_bits) +
		    ((unsigned int)q - (1u << f.man_bits));
	else
		code = (unsigned int)q;
	if (code > f.max_code)
		return overflow_code(f, sign, sat);
	return sign | code;
}

/* decode_float: the value of a code. */
__host__ __device__ __forceinline__ float decode_float(unsigned int code,
    __nv_fp8_interpretation_t interp)
{
	const format f = format_of(interp);
	const unsigned int sign = (code & SIGN_BIT) << (F32_SIGN_SHIFT - 7u);
	const unsigned int exp_mask = (1u << f.exp_bits) - 1u;
	const unsigned int man_mask = (1u << f.man_bits) - 1u;
	const unsigned int e = (code >> f.man_bits) & exp_mask;
	const unsigned int m = code & man_mask;

	if (e == exp_mask && (f.has_inf || m == man_mask))
		return float_from_bits(sign |
		    ((f.has_inf && m == 0u) ? F32_INF : F32_QUIET_NAN));
	if (e == 0u) {
		/* m * 2^(1 - bias - man_bits): an exact product. */
		const int p = 1 - f.bias - (int)f.man_bits;
		const float unit = float_from_bits(
		    (unsigned int)(p + F32_EXP_BIAS) << F32_MAN_BITS);

		const float magnitude = unit * (float)m;

		return sign != 0u ? -magnitude : magnitude;
	}
	return float_from_bits(sign |
	    ((unsigned int)((int)e - f.bias + F32_EXP_BIAS) << F32_MAN_BITS) |
	    (m << (F32_MAN_BITS - f.man_bits)));
}

} /* namespace fp8 */
} /* namespace cuda_native */

#endif /* CUDA_NATIVE_FP8_SOFT_H_ */
