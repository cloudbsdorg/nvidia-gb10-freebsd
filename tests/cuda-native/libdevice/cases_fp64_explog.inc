/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_fp64_explog.inc - exp, log and pow in double: the maximum error in
 * ulp against a quad precision reference over the documented argument
 * classes, at the bound of the CUDA Math API (CUDA C++ Programming Guide,
 * Mathematical Functions appendix: 1 ulp except pow, 2).
 */

#include "libdevice/rows.h"

static void run_fp64_explog()
{
	using namespace ld;
	ULP1(double, __nv_exp, expl(x), -745.5L, 710.0L, ALL_CLASSES, 1)
	ULP1(double, __nv_exp2, exp2l(x), -1080.0L, 1030.0L, ALL_CLASSES, 1)
	ULP1(double, __nv_exp10, powl(10.0L, x), -324.0L, 309.0L, ALL_CLASSES, 1)
	ULP1(double, __nv_expm1, expm1l(x), -40.0L, 710.0L, ALL_CLASSES, 1)
	ULP1(double, __nv_log, logl(x), 1.0e-307L, 1.7e308L, ALL_CLASSES, 1)
	ULP1(double, __nv_log2, log2l(x), 1.0e-307L, 1.7e308L, ALL_CLASSES, 1)
	ULP1(double, __nv_log10, log10l(x), 1.0e-307L, 1.7e308L, ALL_CLASSES, 1)
	ULP1(double, __nv_log1p, log1pl(x), -1.0L, 1.0e20L, ALL_CLASSES, 1)
	/* near one, where the results are small and a cancelling method fails */
	ULP1_NAMED(double, "__nv_log (near 1)", __nv_log, logl(x), 0.5L, 2.0L, CLASS_NORMAL, 1)
	ULP1_NAMED(double, "__nv_log1p (small)", __nv_log1p, log1pl(x), -1.0e-3L, 1.0e-3L, CLASS_NORMAL, 1)
	ULP1_NAMED(double, "__nv_expm1 (small)", __nv_expm1, expm1l(x), -1.0e-3L, 1.0e-3L, CLASS_NORMAL, 1)
	/* subnormal arguments take the same path as the others */
	ULP1_NAMED(double, "__nv_log (subnormal)", __nv_log, logl(x), 5.0e-324L, 2.2e-308L, CLASS_NORMAL, 1)
	ULP1_NAMED(double, "__nv_log2 (subnormal)", __nv_log2, log2l(x), 5.0e-324L, 2.2e-308L, CLASS_NORMAL, 1)
	ULP1_NAMED(double, "__nv_log10 (subnormal)", __nv_log10, log10l(x), 5.0e-324L, 2.2e-308L, CLASS_NORMAL, 1)
	ULP2_NAMED(double, "__nv_pow (subnormal base)", __nv_pow, powl(x, y), 5.0e-324L, 2.2e-308L, CLASS_NORMAL, 0.1L, 3.0L, 2)
	ULP2(double, __nv_pow, powl(x, y), 0.0L, 100.0L, ALL_CLASSES, -30.0L, 30.0L, 2)
	ULP2_NAMED(double, "__nv_pow (negative base)", __nv_pow, powl(x, y), -100.0L, 100.0L, ALL_CLASSES, -30.0L, 30.0L, 2)
	ULP2_NAMED(double, "__nv_pow (wide)", __nv_pow, powl(x, y), 1.0e-200L, 1.0e200L, CLASS_NORMAL, -3.0L, 3.0L, 2)
	/* an integer exponent keeps the sign of a negative base */
	{
		Rng rng(0x243f6a8885a308d3ULL);
		double mx = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			double x = (double)(-50.0L * rng.unit() - 0.001L);
			double y = (double)((int)(rng.next() % 41) - 20);
			double e = ulp_error<double>(__nv_pow(x, y), powl((long double)x, (long double)y));
			if (e > mx || e != e)
				mx = e;
		}
		row("__nv_pow (integer exponent)", mx, 2, mx <= 2);
	}
	{
		/* the C99 Annex F special values, against the C library over a grid of them:
		 * zeros, infinities, NaNs and exact results must be identical, any other
		 * result within an ulp of the library's (the library is not correctly rounded) */
		const double sp[] = {0.0, -0.0, 1.0, -1.0, 2.0, -2.0, 0.5, -0.5, 3.0, -3.0, INFINITY, -INFINITY, NAN, 1e-310, 1e300, -1e300};
		int bad = 0;
		auto agree = [](double got, double lib) {
			if (lib != lib || std::isinf(lib) || lib == 0.0 || lib == 1.0 || lib == -1.0)
				return same_value(got, lib);
			return ulp_error<double>(got, (long double)lib) <= 1.0;
		};
		for (double x : sp) {
			bad += !agree(__nv_log(x), std::log(x)) + !agree(__nv_log2(x), std::log2(x)) +
			    !agree(__nv_log10(x), std::log10(x)) + !agree(__nv_log1p(x), std::log1p(x));
			bad += !agree(__nv_exp(x), std::exp(x)) + !agree(__nv_exp2(x), std::exp2(x)) +
			    !agree(__nv_expm1(x), std::expm1(x));
			bad += !same_value(__nv_nextafter(x, 1.0), std::nextafter(x, 1.0)) +
			    !same_value(__nv_nextafter(x, -0.0), std::nextafter(x, -0.0));
			for (double y : sp)
				bad += !agree(__nv_pow(x, y), std::pow(x, y)) + !same_value(__nv_nextafter(x, y), std::nextafter(x, y));
		}
		row_exact("exp, log, pow, nextafter (C99 special values)", bad);
	}
	ULP2_INT(double, __nv_powi, powl(x, (long double)n), -20.0L, 20.0L, 2)
}
