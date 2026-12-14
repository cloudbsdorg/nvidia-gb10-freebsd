/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp16/soft.h> - cuda-native SDK (Track #2433).  The software
 * conversions of the host path, on the bit patterns of IEEE 754 binary16,
 * and the float bit helpers and rounding modes the bfloat16 part shares
 * (bf16/soft.h holds the bfloat16 conversions).  The device path uses the
 * PTX instructions instead.  The two agree on every finite value, on the
 * zeros and on the infinities; for a NaN, where the PTX ISA leaves the
 * result of cvt unspecified, this path keeps the sign and as much of the
 * payload as binary16 holds, with the quiet bit set.  The test checks this
 * path against the format, case by case.
 *
 * Nothing here is a CUDA name: the functions are in namespace
 * cuda_native::fp16 and are called from the host side of the intrinsics.
 */
#ifndef CUDA_NATIVE_FP16_SOFT_H_
#define CUDA_NATIVE_FP16_SOFT_H_

#include "types.h"

namespace cuda_native {
namespace fp16 {

/* The rounding modes of cvt, and of the Math API names that select them. */
enum round_mode {
	ROUND_NEAREST_EVEN,	/* .rn: __float2half, __float2half_rn */
	ROUND_ZERO,		/* .rz: __float2half_rz */
	ROUND_DOWN,		/* .rm: __float2half_rd, toward minus infinity */
	ROUND_UP		/* .rp: __float2half_ru, toward plus infinity */
};

/* The binary16 encodings the conversions share. */
const unsigned int F16_SIGN = 0x8000u;
const unsigned int F16_EXP_MASK = 0x7C00u;
const unsigned int F16_FRACTION_MASK = 0x03FFu;
const unsigned int F16_INFINITY = 0x7C00u;
const unsigned int F16_QUIET_NAN = 0x7E00u;
const unsigned int F16_MAX_FINITE = 0x7BFFu;
/* The fraction of the smallest normal: its encoding is the exponent 1 and it. */
const unsigned int F16_NORMAL_FRACTION = 0x0400u;

/* The binary32 encodings the conversions share. */
const unsigned int F32_SIGN = 0x80000000u;
const unsigned int F32_EXP_MASK = 0x7F800000u;
const unsigned int F32_FRACTION_MASK = 0x007FFFFFu;
const unsigned int F32_INFINITY = 0x7F800000u;
const unsigned int F32_QUIET_NAN = 0x7FC00000u;
/* The leading one of a binary32 significand, which every normal has. */
const unsigned int F32_SIGNIFICAND_BIT = 0x00800000u;

/*
 * The distances between the two formats.  binary32 has 8 exponent bits to
 * binary16's 5 (so its bias is 127 - 15 higher) and 23 fraction bits to its
 * 10 (so a conversion to binary16 drops 13).
 */
const int F16_BIAS_DELTA = 112;
const unsigned int F16_FRACTION_DELTA = 13;
const unsigned int F32_EXP_SHIFT = 23;
/* The binary32 exponent of an infinity and a NaN: 255. */
const unsigned int F32_INFINITY_EXP = 255;
/* The binary16 exponent of an infinity and a NaN: 31. */
const unsigned int F16_INFINITY_EXP = 31;

/* The dropped bits of a binary32 significand, and their halfway point. */
const unsigned int F16_ROUND_MASK = (1u << F16_FRACTION_DELTA) - 1u;
const unsigned int F16_ROUND_HALF = 1u << (F16_FRACTION_DELTA - 1u);

/* The binary16 exponent field's position in a binary16 word. */
const unsigned int F16_EXP_SHIFT = 10;
/* The exponent of the largest finite binary16 value, 30; 31 is infinity. */
const int F16_MAX_EXP = 30;
/* The exponent of half the smallest subnormal, 2^-25: below it every mode
 * gives zero or the smallest subnormal. */
const int F16_HALF_MIN_EXP = -10;
/* significand >> (14 - e) gives units of 2^-24 in the subnormal range. */
const int F16_SUBNORMAL_SHIFT = 14;
/* The binary32 biased exponent of a binary16 subnormal: 127 - 15 + 1. */
const unsigned int F32_F16_SUBNORMAL_BIAS = 113;

/* bits_of_float: the binary32 encoding of f. */
__host__ __device__ __forceinline__ unsigned int bits_of_float(float f)
{
	unsigned int u;

	__builtin_memcpy(&u, &f, sizeof u);
	return u;
}

/* float_of_bits: the float whose binary32 encoding is u. */
__host__ __device__ __forceinline__ float float_of_bits(unsigned int u)
{
	float f;

	__builtin_memcpy(&f, &u, sizeof f);
	return f;
}

/*
 * rounds_away: 1 when the magnitude must grow by one unit in the last place.
 * sign is nonzero for a negative value, magnitude the truncated result, rest
 * the dropped bits and halfway their halfway point.  The modes are the ones
 * of cvt: .rn, .rz, .rm and .rp.
 */
__host__ __device__ __forceinline__ int rounds_away(enum round_mode mode,
    unsigned int sign, unsigned long long magnitude,
    unsigned long long rest, unsigned long long halfway)
{
	switch (mode) {
	case ROUND_NEAREST_EVEN:
		return rest > halfway ||
		    (rest == halfway && (magnitude & 1ull) != 0);
	case ROUND_ZERO:
		return 0;
	case ROUND_DOWN:
		return rest != 0 && sign != 0;
	case ROUND_UP:
		return rest != 0 && sign == 0;
	}
	return 0;
}

/* f16_overflow: the result of a magnitude too large for binary16. */
__host__ __device__ __forceinline__ unsigned short f16_overflow(unsigned int sign,
    enum round_mode mode)
{
	const int toward_zero = mode == ROUND_ZERO ||
	    (mode == ROUND_DOWN && sign == 0) ||
	    (mode == ROUND_UP && sign != 0);

	return (unsigned short)(sign |
	    (toward_zero ? F16_MAX_FINITE : F16_INFINITY));
}

/*
 * f32_bits_to_f16: the binary16 encoding of the binary32 value f, rounded
 * by mode.  An infinity keeps its sign; a NaN becomes a quiet NaN that
 * keeps the sign and the top ten bits of the payload.
 */
__host__ __device__ __forceinline__ unsigned short f32_bits_to_f16(unsigned int f,
    enum round_mode mode)
{
	const unsigned int sign = (f >> 16) & F16_SIGN;
	const unsigned int exp = (f & F32_EXP_MASK) >> F32_EXP_SHIFT;
	const unsigned int fraction = f & F32_FRACTION_MASK;
	const unsigned int significand = fraction | F32_SIGNIFICAND_BIT;
	int e;

	if (exp == F32_INFINITY_EXP) {
		if (fraction == 0)
			return (unsigned short)(sign | F16_INFINITY);
		return (unsigned short)(sign | F16_QUIET_NAN |
		    (fraction >> F16_FRACTION_DELTA));
	}
	/* e is the binary16 exponent of the value: 1 is the smallest normal. */
	e = (int)exp - F16_BIAS_DELTA;
	if (e < F16_HALF_MIN_EXP) {
		/*
		 * Below half the smallest subnormal the result is zero, or the
		 * smallest subnormal when the mode rounds away from zero.
		 * rounds_away with a zero magnitude and the magnitude itself as
		 * the rest gives exactly that: a value this small is below every
		 * halfway point, so .rn and .rz give zero.
		 */
		if (rounds_away(mode, sign, 0, f & ~F32_SIGN, F32_SIGN))
			return (unsigned short)(sign | 1u);
		return (unsigned short)sign;
	}
	if (e > F16_MAX_EXP)
		return f16_overflow(sign, mode);
	if (e >= 1) {
		unsigned int kept =
		    (significand >> F16_FRACTION_DELTA) & F16_FRACTION_MASK;
		const unsigned int rest = significand & F16_ROUND_MASK;

		kept += (unsigned int)rounds_away(mode, sign, kept, rest,
		    F16_ROUND_HALF);
		if (kept == F16_NORMAL_FRACTION) {
			kept = 0;
			e++;
			if (e > F16_MAX_EXP)
				return f16_overflow(sign, mode);
		}
		return (unsigned short)(sign |
		    ((unsigned int)e << F16_EXP_SHIFT) | kept);
	}
	{
		/* A subnormal result: significand >> (14 - e) units of 2^-24. */
		const unsigned int shift =
		    (unsigned int)(F16_SUBNORMAL_SHIFT - e);
		unsigned int kept = significand >> shift;
		const unsigned int rest = significand & ((1u << shift) - 1u);
		const unsigned int halfway = 1u << (shift - 1u);

		kept += (unsigned int)rounds_away(mode, sign, kept, rest,
		    halfway);
		/* kept == 0x400 is the smallest normal, whose encoding is this. */
		return (unsigned short)(sign | kept);
	}
}

/*
 * f16_bits_to_f32: the binary32 encoding of the binary16 value h, which is
 * exact.  A NaN becomes a quiet NaN that keeps the sign and the payload.
 */
__host__ __device__ __forceinline__ unsigned int f16_bits_to_f32(unsigned short h)
{
	const unsigned int sign = ((unsigned int)h & F16_SIGN) << 16;
	const unsigned int exp =
	    ((unsigned int)h & F16_EXP_MASK) >> F16_EXP_SHIFT;
	unsigned int fraction = (unsigned int)h & F16_FRACTION_MASK;

	if (exp == 0) {
		unsigned int shift = 0;

		if (fraction == 0)
			return sign;
		while ((fraction & F16_NORMAL_FRACTION) == 0) {
			fraction <<= 1;
			shift++;
		}
		return sign |
		    ((F32_F16_SUBNORMAL_BIAS - shift) << F32_EXP_SHIFT) |
		    ((fraction & F16_FRACTION_MASK) << F16_FRACTION_DELTA);
	}
	if (exp == F16_INFINITY_EXP) {
		if (fraction == 0)
			return sign | F32_INFINITY;
		return sign | F32_QUIET_NAN |
		    (fraction << F16_FRACTION_DELTA);
	}
	return sign | ((exp + F16_BIAS_DELTA) << F32_EXP_SHIFT) |
	    (fraction << F16_FRACTION_DELTA);
}

/* ---- the integer and double conversions, in one rounding step ------------- */

/* bits_of_double: the IEEE 754 binary64 encoding of d. */
__host__ __device__ __forceinline__ unsigned long long bits_of_double(double d)
{
	unsigned long long u;

	__builtin_memcpy(&u, &d, sizeof u);
	return u;
}

/* The binary64 encodings and distances the double conversions share. */
const unsigned long long F64_SIGN = 0x8000000000000000ull;
const unsigned long long F64_FRACTION_MASK = 0x000FFFFFFFFFFFFFull;
const unsigned long long F64_SIGNIFICAND_BIT = 0x0010000000000000ull;
const unsigned int F64_EXP_MAX = 0x7FFu;
/* 1023 - 15: the binary64 bias less the binary16 bias. */
const int F64_BIAS_DELTA = 1008;
/* 52 - 10: the fraction bits a conversion from binary64 drops. */
const unsigned int F64_F16_FRACTION_DELTA = 42;

/*
 * u64_to_f16: the binary16 encoding of an integer magnitude, rounded by mode
 * in one step; sign is the sign bit in its final position.  Every integer up
 * to 2048 is exact; above it the rounding keeps the 11 significand bits.
 */
inline unsigned short u64_to_f16(unsigned long long mag, unsigned int sign,
    enum round_mode mode)
{
	int b;
	unsigned long long kept, rest, halfway;
	unsigned int e;

	if (mag == 0)
		return (unsigned short)sign;
	for (b = 63; b > 0; b--)
		if ((mag & (1ull << b)) != 0)
			break;
	if (b <= 10)
		return (unsigned short)(sign |
		    ((unsigned int)(b + 15) << F16_EXP_SHIFT) |
		    (unsigned int)((mag - (1ull << b)) << (10 - b)));
	kept = mag >> (b - 10);
	rest = mag & ((1ull << (b - 10)) - 1ull);
	halfway = 1ull << (b - 11);
	kept += (unsigned long long)rounds_away(mode, sign, kept, rest,
	    halfway);
	e = (unsigned int)b;
	if (kept == (1ull << 11)) {
		kept = 0;
		e++;
	}
	if (e > 15)
		return f16_overflow(sign, mode);
	return (unsigned short)(sign | ((e + 15) << F16_EXP_SHIFT) |
	    (unsigned int)(kept & F16_FRACTION_MASK));
}

/* s64_to_f16: the same for a signed integer, without negating the most
 * negative value. */
inline unsigned short s64_to_f16(long long v, enum round_mode mode)
{
	const unsigned int sign = v < 0 ? F16_SIGN : 0u;
	const unsigned long long mag = v < 0 ?
	    0ull - (unsigned long long)v : (unsigned long long)v;

	return u64_to_f16(mag, sign, mode);
}

/*
 * f64_bits_to_f16: the binary16 encoding of the binary64 value, rounded by
 * mode in one step.  A NaN keeps the sign and the top ten bits of its
 * payload, quieted.
 */
inline unsigned short f64_bits_to_f16(unsigned long long bits,
    enum round_mode mode)
{
	const unsigned int sign = (unsigned int)((bits >> 48) & F16_SIGN);
	const unsigned int exp = (unsigned int)((bits >> 52) & F64_EXP_MAX);
	const unsigned long long fraction = bits & F64_FRACTION_MASK;
	const unsigned long long significand = fraction | F64_SIGNIFICAND_BIT;
	int e;

	if (exp == F64_EXP_MAX) {
		if (fraction == 0)
			return (unsigned short)(sign | F16_INFINITY);
		return (unsigned short)(sign | F16_QUIET_NAN |
		    (unsigned int)((fraction >> F64_F16_FRACTION_DELTA) &
		    F16_FRACTION_MASK));
	}
	e = (int)exp - F64_BIAS_DELTA;
	if (e < F16_HALF_MIN_EXP) {
		if (rounds_away(mode, sign, 0, bits & ~F64_SIGN, F64_SIGN))
			return (unsigned short)(sign | 1u);
		return (unsigned short)sign;
	}
	if (e > F16_MAX_EXP)
		return f16_overflow(sign, mode);
	if (e >= 1) {
		unsigned long long kept =
		    (significand >> F64_F16_FRACTION_DELTA) &
		    F16_FRACTION_MASK;
		const unsigned long long rest = significand &
		    ((1ull << F64_F16_FRACTION_DELTA) - 1ull);

		kept += (unsigned long long)rounds_away(mode, sign, kept, rest,
		    1ull << (F64_F16_FRACTION_DELTA - 1u));
		if (kept == F16_NORMAL_FRACTION) {
			kept = 0;
			e++;
			if (e > F16_MAX_EXP)
				return f16_overflow(sign, mode);
		}
		return (unsigned short)(sign |
		    ((unsigned int)e << F16_EXP_SHIFT) | (unsigned int)kept);
	}
	{
		/* A subnormal result: significand >> (43 - e) units of 2^-24. */
		const unsigned int shift = (unsigned int)(43 - e);
		unsigned long long kept = significand >> shift;
		const unsigned long long rest = significand &
		    ((1ull << shift) - 1ull);
		const unsigned long long halfway = 1ull << (shift - 1u);

		kept += (unsigned long long)rounds_away(mode, sign, kept, rest,
		    halfway);
		return (unsigned short)(sign | (unsigned int)kept);
	}
}

} /* namespace fp16 */
} /* namespace cuda_native */

#endif /* CUDA_NATIVE_FP16_SOFT_H_ */
