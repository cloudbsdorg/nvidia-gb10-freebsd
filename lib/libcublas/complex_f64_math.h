/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_COMPLEX_F64_MATH_H_
#define CB_COMPLEX_F64_MATH_H_

#include <math.h>

#include "../cuda-native/sdk/include/cuComplex.h"

#ifdef __CUDACC__
#define CB_COMPLEX_HD __host__ __device__
#else
#define CB_COMPLEX_HD
#endif

/* Both native libc and CUDA libdevice provide binary exponent scaling. */
struct cb_scaled_f64 {
	double fraction;
	int exponent;
};

static inline CB_COMPLEX_HD struct cb_scaled_f64
cb_f64_split(double value)
{
	struct cb_scaled_f64 out;

	out.fraction = frexp(value, &out.exponent);
	return (out);
}

static inline CB_COMPLEX_HD struct cb_scaled_f64
cb_f64_multiply_scaled(struct cb_scaled_f64 lhs, struct cb_scaled_f64 rhs)
{
	const struct cb_scaled_f64 out = {
		lhs.fraction * rhs.fraction, lhs.exponent + rhs.exponent
	};

	return (out);
}

static inline CB_COMPLEX_HD struct cb_scaled_f64
cb_f64_add_scaled(struct cb_scaled_f64 lhs, struct cb_scaled_f64 rhs)
{
	if (lhs.fraction == 0.0)
		return (rhs);
	if (rhs.fraction == 0.0)
		return (lhs);
	if (rhs.exponent > lhs.exponent) {
		const struct cb_scaled_f64 smaller = lhs;

		lhs = rhs;
		rhs = smaller;
	}
	lhs.fraction += ldexp(rhs.fraction, rhs.exponent - lhs.exponent);
	return (lhs);
}

static inline CB_COMPLEX_HD double
cb_f64_divide_scaled(struct cb_scaled_f64 lhs, struct cb_scaled_f64 rhs)
{
	return (ldexp(lhs.fraction / rhs.fraction, lhs.exponent - rhs.exponent));
}

/* Keep each product's exponent separately so large denominators do not
 * overflow when squared and small components keep their contribution. */
static inline CB_COMPLEX_HD cuDoubleComplex
cb_c64_divide(cuDoubleComplex numerator, cuDoubleComplex denominator)
{
	const double a = numerator.x, b = numerator.y;
	const double c = denominator.x, d = denominator.y;

	if (!__builtin_isfinite(a) || !__builtin_isfinite(b) ||
	    !__builtin_isfinite(c) || !__builtin_isfinite(d) ||
	    (c == 0.0 && d == 0.0)) {
		const double squared = c * c + d * d;
		const cuDoubleComplex out = {
			(a * c + b * d) / squared,
			(b * c - a * d) / squared
		};

		return (out);
	}

	const struct cb_scaled_f64 nr = cb_f64_split(a), ni = cb_f64_split(b);
	const struct cb_scaled_f64 dr = cb_f64_split(c), di = cb_f64_split(d);
	const struct cb_scaled_f64 squared = cb_f64_add_scaled(
	    cb_f64_multiply_scaled(dr, dr), cb_f64_multiply_scaled(di, di));
	const struct cb_scaled_f64 real = cb_f64_add_scaled(
	    cb_f64_multiply_scaled(nr, dr), cb_f64_multiply_scaled(ni, di));
	const struct cb_scaled_f64 conjugate_di = { -di.fraction, di.exponent };
	const struct cb_scaled_f64 imag = cb_f64_add_scaled(
	    cb_f64_multiply_scaled(ni, dr),
	    cb_f64_multiply_scaled(nr, conjugate_di));
	const cuDoubleComplex out = {
		cb_f64_divide_scaled(real, squared),
		cb_f64_divide_scaled(imag, squared)
	};

	return (out);
}

#undef CB_COMPLEX_HD
#endif /* CB_COMPLEX_F64_MATH_H_ */
