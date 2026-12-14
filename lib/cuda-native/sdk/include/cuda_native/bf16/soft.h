/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/bf16/soft.h> - cuda-native SDK (Track #2433).  The software
 * conversions of the host path for bfloat16, the format that keeps the sign,
 * the exponent and the top seven fraction bits of an IEEE 754 binary32
 * value.  The device path uses the PTX instructions instead; the rounding
 * rules and the float bit helpers are the fp16 part's, which owns them, so
 * that the two families cannot round differently.
 *
 * A NaN keeps its sign and the top seven bits of its payload, with the quiet
 * bit set.  The PTX ISA says that the NaN of cvt.f32.bf16 is unspecified, so
 * the payloads of the two paths may differ.
 *
 * Nothing here is a CUDA name: the functions are in namespace
 * cuda_native::bf16 and are called from the host side of the intrinsics.
 */
#ifndef CUDA_NATIVE_BF16_SOFT_H_
#define CUDA_NATIVE_BF16_SOFT_H_

#include "cuda_native/fp16/convert.h"

namespace cuda_native {
namespace bf16 {

/* The bfloat16 encodings the conversions share. */
const unsigned int BF16_QUIET_BIT = 0x0040u;

/*
 * bfloat16 keeps the top 16 bits of a binary32, so a conversion to it drops
 * those 16 bits (their halfway point is 0x8000) and a conversion from it
 * shifts them back up.
 */
const unsigned int BF16_ROUND_HALF = 0x8000u;
const unsigned int BF16_DROPPED_MASK = 0xFFFFu;
const unsigned int BF16_DROPPED_BITS = 16;

/*
 * f32_bits_to_bf16: the bfloat16 encoding of the binary32 value f, rounded
 * by mode.  A NaN becomes a quiet NaN that keeps the sign and the top seven
 * bits of the payload; that case comes first, because the rounding below
 * would carry a NaN into an infinity.
 */
__host__ __device__ __forceinline__ unsigned short f32_bits_to_bf16(unsigned int f,
    enum fp16::round_mode mode)
{
	const unsigned int top = f >> BF16_DROPPED_BITS;
	const unsigned int rest = f & BF16_DROPPED_MASK;
	const unsigned int sign = (f & fp16::F32_SIGN) != 0;
	unsigned int kept;

	if ((f & ~fp16::F32_SIGN) > fp16::F32_INFINITY)
		return (unsigned short)(top | BF16_QUIET_BIT);
	kept = top;
	kept += (unsigned int)fp16::rounds_away(mode, sign, kept, rest,
	    BF16_ROUND_HALF);
	return (unsigned short)kept;
}

/* bf16_bits_to_f32: the binary32 encoding of the bfloat16 value b. */
__host__ __device__ __forceinline__ unsigned int bf16_bits_to_f32(unsigned short b)
{
	return (unsigned int)b << BF16_DROPPED_BITS;
}

/* bf16_overflow: the result of a magnitude too large for bfloat16. */
__host__ __device__ __forceinline__ unsigned short bf16_overflow(unsigned int sign,
    enum fp16::round_mode mode)
{
	const int toward_zero = mode == fp16::ROUND_ZERO ||
	    (mode == fp16::ROUND_DOWN && sign == 0) ||
	    (mode == fp16::ROUND_UP && sign != 0);

	return (unsigned short)(sign | (toward_zero ? 0x7F7Fu : 0x7F80u));
}

/* The bfloat16 distances: 52 - 7 fraction bits dropped from a binary64, and
 * the bias difference 1023 - 127. */
const unsigned int BF16_F64_FRACTION_DELTA = 45;
const int BF16_F64_BIAS_DELTA = 896;
/* The bfloat16 biased exponent of the largest finite value: 254. */
const int BF16_MAX_EXP = 254;
/* The exponent of half the smallest bfloat16 subnormal, 2^-134. */
const int BF16_HALF_MIN_EXP = -7;

/*
 * u64_to_bf16: the bfloat16 encoding of an integer magnitude, rounded by
 * mode in one step; sign is the sign bit in its final position.  Every
 * integer up to 256 is exact; above it the rounding keeps the 8 significand
 * bits.
 */
__host__ __device__ __forceinline__ unsigned short u64_to_bf16(
    unsigned long long mag, unsigned int sign,
    enum fp16::round_mode mode)
{
	int b;
	unsigned long long kept, rest, halfway;
	unsigned int e;

	if (mag == 0)
		return (unsigned short)sign;
	for (b = 63; b > 0; b--)
		if ((mag & (1ull << b)) != 0)
			break;
	if (b <= 7)
		return (unsigned short)(sign | ((unsigned int)(b + 127) << 7) |
		    (unsigned int)((mag - (1ull << b)) << (7 - b)));
	kept = mag >> (b - 7);
	rest = mag & ((1ull << (b - 7)) - 1ull);
	halfway = 1ull << (b - 8);
	kept += (unsigned long long)fp16::rounds_away(mode, sign, kept, rest,
	    halfway);
	e = (unsigned int)b;
	if (kept == (1ull << 8)) {
		kept = 0;
		e++;
	}
	/* A 64-bit integer is far below bfloat16's largest finite value (about
	 * 2^128), so no carry here can overflow. */
	return (unsigned short)(sign | ((e + 127) << 7) |
	    (unsigned int)(kept & 0x7Fu));
}

/* s64_to_bf16: the same for a signed integer, without negating the most
 * negative value. */
__host__ __device__ __forceinline__ unsigned short s64_to_bf16(long long v,
    enum fp16::round_mode mode)
{
	const unsigned int sign = v < 0 ? 0x8000u : 0u;
	const unsigned long long mag = v < 0 ?
	    0ull - (unsigned long long)v : (unsigned long long)v;

	return u64_to_bf16(mag, sign, mode);
}

/*
 * f64_bits_to_bf16: the bfloat16 encoding of the binary64 value, rounded by
 * mode in one step.  A NaN keeps the sign and the top seven bits of its
 * payload, quieted.
 */
__host__ __device__ __forceinline__ unsigned short f64_bits_to_bf16(
    unsigned long long bits, enum fp16::round_mode mode)
{
	const unsigned int sign = (unsigned int)((bits >> 48) & 0x8000u);
	const unsigned int exp = (unsigned int)((bits >> 52) & 0x7FFu);
	const unsigned long long fraction = bits & 0x000FFFFFFFFFFFFFull;
	const unsigned long long significand = fraction | 0x0010000000000000ull;
	int e;

	if (exp == 0x7FFu) {
		if (fraction == 0)
			return (unsigned short)(sign | 0x7F80u);
		return (unsigned short)(sign | 0x7FC0u |
		    (unsigned int)((fraction >> BF16_F64_FRACTION_DELTA) &
		    0x7Fu));
	}
	e = (int)exp - BF16_F64_BIAS_DELTA;
	if (e < BF16_HALF_MIN_EXP) {
		if (fp16::rounds_away(mode, sign, 0, bits & ~fp16::F64_SIGN,
		    fp16::F64_SIGN))
			return (unsigned short)(sign | 1u);
		return (unsigned short)sign;
	}
	if (e > BF16_MAX_EXP)
		return bf16_overflow(sign, mode);
	if (e >= 1) {
		unsigned long long kept =
		    (significand >> BF16_F64_FRACTION_DELTA) & 0x7Fu;
		const unsigned long long rest = significand &
		    ((1ull << BF16_F64_FRACTION_DELTA) - 1ull);

		kept += (unsigned long long)fp16::rounds_away(mode, sign, kept,
		    rest, 1ull << (BF16_F64_FRACTION_DELTA - 1u));
		if (kept == 0x80u) {
			kept = 0;
			e++;
			if (e > BF16_MAX_EXP)
				return bf16_overflow(sign, mode);
		}
		return (unsigned short)(sign | ((unsigned int)e << 7) |
		    (unsigned int)kept);
	}
	{
		/* A subnormal result: significand >> (46 - e) units of 2^-133. */
		const unsigned int shift = (unsigned int)(46 - e);
		unsigned long long kept = significand >> shift;
		const unsigned long long rest = significand &
		    ((1ull << shift) - 1ull);
		const unsigned long long halfway = 1ull << (shift - 1u);

		kept += (unsigned long long)fp16::rounds_away(mode, sign, kept,
		    rest, halfway);
		return (unsigned short)(sign | (unsigned int)kept);
	}
}

} /* namespace bf16 */
} /* namespace cuda_native */

#endif /* CUDA_NATIVE_BF16_SOFT_H_ */
