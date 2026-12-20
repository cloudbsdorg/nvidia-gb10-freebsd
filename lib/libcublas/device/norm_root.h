/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_NORM_ROOT_H
#define CB_NORM_ROOT_H

#include <stdint.h>

/*
 * Scaled norms only take roots of finite sumsq >= 1. Consume two bits
 * per step, starting with the leading one and a possible odd exponent
 * bit. For prefix r the next trial square costs (2r+1)^2 - (2r)^2.
 * The remainder fits in precision + 2 bits. Round up precisely when
 * the remainder exceeds r (the midpoint square ends in a quarter).
 */
template<class Float, class Word, unsigned Fraction, unsigned Bias>
static inline CB_REDUCE_HD Float
cb_norm_root(Float value)
{
	const Word hidden = Word(1) << Fraction;
	const Word bits = __builtin_bit_cast(Word, value);
	const unsigned exponent = (bits >> Fraction) - Bias;
	Word digits = ((bits & (hidden - 1)) | hidden) << (exponent & 1);
	Word root = 0, remainder = 0;

	for (unsigned i = 0; i <= Fraction; ++i) {
		remainder = (remainder << 2) | (digits >> Fraction);
		digits = (digits & (hidden - 1)) << 2;
		const Word trial = (root << 2) | 1;
		root <<= 1;
		if (remainder >= trial) {
			remainder -= trial;
			++root;
		}
	}
	root += remainder > root;
	const Word result = (Word(Bias + exponent / 2 - 1) << Fraction) + root;
	return (__builtin_bit_cast(Float, result));
}

/* A reciprocal of a divisor above 2^1022 is subnormal in binary64.
 * Scale both operands by the same exact power of two before division. */
static inline CB_REDUCE_HD double
cb_norm_division_scale(double divisor)
{
	constexpr double reciprocal_limit = 0x1p1022;
	constexpr double downscale = 0.25;

	return (divisor > reciprocal_limit ? downscale : 1.0);
}

/* IEEE binary32 and binary64 fraction widths and exponent biases. */
static inline CB_REDUCE_HD float
cb_norm_root_f32(float value)
{
	return (cb_norm_root<float, uint32_t, 23, 127>(value));
}

static inline CB_REDUCE_HD double
cb_norm_root_f64(double value)
{
	return (cb_norm_root<double, uint64_t, 52, 1023>(value));
}
#endif
