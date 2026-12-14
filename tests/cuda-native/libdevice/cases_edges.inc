/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_edges.inc - the double functions at the edges of their domains: the
 * largest and smallest finite values, subnormals, zeros of both signs, the
 * overflow and underflow thresholds, integers near 2^52.  Where the C library
 * has the same function, whether the result is a NaN, an infinity or finite
 * (and the sign of an infinity or a zero) must agree; the values are the
 * business of the ulp rows.
 */

#include "libdevice/rows.h"

static const double kEdgeArgs[] = {
	DBL_MAX, 1e308, 5.7e307, 1e300, -1e300, -DBL_MAX, DBL_MIN, 5e-324, -5e-324, 1e-300, 1e-310,
	1e10, 1e100, 0.0, -0.0, 1.0, -1.0, 2.0, 0.5, 700.0, 710.0, -710.0, 745.0, -745.0, 1e-5, 30.0,
	40.0, 100.0, -100.0, 170.0, 171.7, -170.5, 1e5, 1e15, 4503599627370497.0, 25.0, 24.999, 25.001,
	-0.5, 1e-60, 1e-18, 3e-19
};

/* kind: 0 NaN / inf / finite and the signs of zero and inf agree */
static bool same_class(double got, double lib)
{
	if (got != got || lib != lib)
		return (got != got) == (lib != lib);
	if (std::isinf(got) || std::isinf(lib))
		return std::isinf(got) == std::isinf(lib) && std::signbit(got) == std::signbit(lib);
	if (got == 0.0 || lib == 0.0)
		return got == 0.0 && lib == 0.0 && std::signbit(got) == std::signbit(lib);
	return true;
}

#define EDGE1(F, L) for (double x : kEdgeArgs) bad += !same_class(__nv_##F(x), L(x));

static void run_edges()
{
	int bad = 0;
	EDGE1(exp, std::exp) EDGE1(exp2, std::exp2) EDGE1(expm1, std::expm1) EDGE1(log, std::log) EDGE1(log2, std::log2)
	EDGE1(log10, std::log10) EDGE1(log1p, std::log1p) EDGE1(sin, std::sin) EDGE1(cos, std::cos) EDGE1(tan, std::tan)
	EDGE1(asin, std::asin) EDGE1(acos, std::acos) EDGE1(atan, std::atan) EDGE1(sinh, std::sinh) EDGE1(cosh, std::cosh)
	EDGE1(tanh, std::tanh) EDGE1(asinh, std::asinh) EDGE1(acosh, std::acosh) EDGE1(atanh, std::atanh)
	EDGE1(erf, std::erf) EDGE1(erfc, std::erfc) EDGE1(lgamma, std::lgamma) EDGE1(tgamma, std::tgamma)
	EDGE1(cbrt, std::cbrt) EDGE1(sqrt, std::sqrt) EDGE1(j0, ::j0) EDGE1(j1, ::j1) EDGE1(y0, ::y0) EDGE1(y1, ::y1)
	row_exact("double functions at the edges of their domains", bad);
	bad = 0;
	for (double x : kEdgeArgs)
		for (double y : kEdgeArgs) {
			bad += !same_class(__nv_pow(x, y), std::pow(x, y)) + !same_class(__nv_atan2(x, y), std::atan2(x, y)) +
			    !same_class(__nv_hypot(x, y), std::hypot(x, y)) + !same_class(__nv_fmod(x, y), std::fmod(x, y)) +
			    !same_class(__nv_remainder(x, y), std::remainder(x, y));
		}
	row_exact("pow, atan2, hypot, fmod, remainder at the edges", bad);
	{
		/* jn and yn of every order at tiny, ordinary and huge arguments: finite where the C library is, -inf and 0 where it is */
		const double xs[] = {1e-300, 1e-200, 1e-100, 1e-50, 1e-10, 1e-3, 0.5, 5.0, 50.0, 500.0, 5e3, 1e10, 1e300, DBL_MAX, 5e-324, 24.9, 25.1};
		const int ns[] = {2, 3, 10, 50, 128, 500, 2000};
		int b = 0;
		for (int n : ns)
			for (double x : xs) {
				double j = __nv_jn(n, x), jl = ::jn(n, x), y = __nv_yn(n, x), yl = ::yn(n, x);
				b += (j != j) || fabs(j - jl) > 1e-12 + 1e-9 * fabs(jl);
				b += !same_class(y, yl) && !(std::isfinite(y) && std::isfinite(yl));
				b += std::isfinite(y) && std::isfinite(yl) && fabs(y - yl) > 1e-9 * fabs(yl) + 1e-12;
			}
		row_exact("jn, yn at tiny, ordinary and huge arguments", b);
	}
	{
		/* the far arguments of the Bessel functions are tiny, never NaN */
		int b = 0;
		const double far[] = {1e300, 1e305, 1e308, DBL_MAX};
		for (double x : far)
			b += (std::fabs(__nv_j0(x)) > 1e-100) + (std::fabs(__nv_j1(x)) > 1e-100) + (std::fabs(__nv_y0(x)) > 1e-100) +
			    (std::fabs(__nv_y1(x)) > 1e-100) + (__nv_j0(x) != __nv_j0(x)) + (__nv_y1(x) != __nv_y1(x));
		row_exact("Bessel functions of the largest arguments are small, not NaN", b);
	}
}
