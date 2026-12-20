// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cassert>
#include <cmath>
#include <cstdint>
#include <random>
#include <limits>

#define CB_REDUCE_HD
#include "device/norm_root.h"

int
main()
{
	// GPU division may flush a subnormal reciprocal to zero. Exercise the
	// large 3-4-5 case from the device suite with that constraint.
	constexpr double large = std::numeric_limits<double>::max() / 8;
	const double divisor = 4 * large;
	const double factor = cb_norm_division_scale(divisor);
	const double reciprocal = 1 / (divisor * factor);
	assert(std::isnormal(reciprocal));
	const double ratio = (3 * large * factor) * reciprocal;
	assert(cb_norm_root_f64(1 + ratio * ratio) == 1.25);
	assert(cb_norm_root_f64(1.5625) == 1.25);

	// Scaled real and complex sums have at most two terms per int index.
	constexpr unsigned max_exponent = 32;
	constexpr unsigned samples = 4096;
	std::mt19937_64 random(0);
	std::uniform_real_distribution<double> mantissa(1, 2);

	for (unsigned e = 0; e <= max_exponent; ++e) {
		for (unsigned i = 0; i < samples; ++i) {
			const double d = std::ldexp(i == 0 ? 1 : mantissa(random), e);
			const float f = static_cast<float>(d);
			assert(cb_norm_root_f32(f) == std::sqrt(f));
			assert(cb_norm_root_f64(d) == std::sqrt(d));
		}
	}
}
