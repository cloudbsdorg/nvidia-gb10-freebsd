/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp4/soft.h> - cuda-native SDK (Track #2433).  The software
 * conversions of the 4-bit format E2M1: a binary64 value to a code in any of
 * the four rounding modes, and a code to a binary32 value, exact, in integer
 * arithmetic.  The host path of every conversion is these two functions; the
 * device path uses them where no PTX instruction applies (below the
 * architectures that have the conversion, and every rounding but to nearest).
 *
 * Magnitudes are compared in units of one half, where the eight codes are the
 * integers 0 1 2 3 4 6 8 12 (0, 0.5, 1, 1.5, 2, 3, 4, 6).  Every source the
 * API converts (half, bfloat16, float) widens to binary64 exactly, so one
 * encode serves them all and nothing rounds twice.
 *
 * encode: the conversion always saturates (E2M1 has no infinity): a value
 * beyond 6 and an infinity give the largest finite value of the sign.  Round
 * to nearest ties to the even code; round toward zero takes the code at or
 * below the magnitude; round toward plus or minus infinity takes the code
 * above the magnitude when the value moves that way, else the code below.
 * A NaN gives the largest positive finite value (the format has no NaN; the
 * PTX ISA does not say what its instruction makes of one).  A value that
 * rounds to zero keeps its sign.
 */
#ifndef CUDA_NATIVE_FP4_SOFT_H_
#define CUDA_NATIVE_FP4_SOFT_H_

#include "types.h"

namespace cuda_native {
namespace fp4 {

/* half_units: the magnitude of a code, in units of one half. */
__host__ __device__ __forceinline__ unsigned int half_units(unsigned int code)
{
	const unsigned int e = (code & MAGNITUDE_MASK) >> EXP_SHIFT;
	const unsigned int m = code & MANTISSA_MASK;

	return e == 0u ? m : ((2u + m) << (e - 1u));
}

__host__ __device__ __forceinline__ float float_from_bits(unsigned int u)
{
	return __builtin_bit_cast(float, u);
}

/* decode_float: the value of a code. */
__host__ __device__ __forceinline__ float decode_float(unsigned int code)
{
	const float magnitude = 0.5f * (float)half_units(code);

	return (code & SIGN_BIT) != 0u ? -magnitude : magnitude;
}

/* encode_double: the code of v, in the rounding mode (see the top). */
__host__ __device__ __forceinline__ unsigned int encode_double(double v,
    enum cudaRoundMode mode)
{
	const unsigned long long bits = __builtin_bit_cast(unsigned long long, v);
	const bool negative = (bits >> F64_SIGN_SHIFT) != 0ull;
	const unsigned int sign = negative ? SIGN_BIT : 0u;
	const double a2 = 2.0 * (negative ? -v : v);	/* the magnitude, in halves */
	unsigned int lo = 0u, best;
	bool exact, up;

	if (v != v)
		return MAX_CODE;
	if (a2 >= (double)half_units(MAX_CODE))
		return sign | MAX_CODE;
	/* The largest code at or below the magnitude: a scan of the eight codes. */
	for (unsigned int code = 1u; code <= MAX_CODE; code++)
		if ((double)half_units(code) <= a2)
			lo = code;
	exact = (double)half_units(lo) == a2;
	switch (mode) {
	case cudaRoundZero:
		return sign | lo;
	case cudaRoundPosInf:
		up = !negative && !exact;
		return sign | (up ? lo + 1u : lo);
	case cudaRoundMinInf:
		up = negative && !exact;
		return sign | (up ? lo + 1u : lo);
	default:
		break;
	}
	if (exact)
		return sign | lo;
	{
		const double below = a2 - (double)half_units(lo);
		const double above = (double)half_units(lo + 1u) - a2;

		best = below < above ? lo : (below > above ? lo + 1u :
		    ((lo & 1u) == 0u ? lo : lo + 1u));
	}
	return sign | best;
}

} /* namespace fp4 */
} /* namespace cuda_native */

#endif /* CUDA_NATIVE_FP4_SOFT_H_ */
