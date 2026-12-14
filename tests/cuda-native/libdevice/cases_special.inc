/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_special.inc - the gamma and Bessel functions against references in
 * quad precision.  Bounds (CUDA Math API, double / float): lgamma 4 / 6 ulp
 * outside the interval around the negative roots, tgamma 10 / 5 ulp; j0 j1
 * y0 y1 7 / 9 ulp for |x| < 8 and an absolute error 5e-12 / 2.2e-6 beyond;
 * jn (n = 128) and yn (|x| > 1.5 n) absolute 5e-12 / 2.2e-6; cyl_bessel_i0
 * and i1 6 ulp.  The Bessel references are independent code: the power
 * series in quad precision for x up to 40, Miller's recurrence for jn, and
 * for larger x the C library's j0, j1, y0, y1 (absolute rows only).
 */

#include "libdevice/rows.h"
#include "libdevice/refs.h"

static long double ref_lgamma_neg(long double x)
{
	return lgammal(x);
}

static void run_special()
{
	using namespace ld;
	ULP1_NAMED(double, "__nv_lgamma (x > 0)", __nv_lgamma, lgammal(x), 1.0e-300L, 1.0e3L, CLASS_NORMAL | CLASS_LARGE, 4)
	ULP1_NAMED(double, "__nv_lgamma (near 1 and 2)", __nv_lgamma, lgammal(x), 0.6L, 2.6L, CLASS_NORMAL, 4)
	ULP1_NAMED(double, "__nv_lgamma (large)", __nv_lgamma, lgammal(x), 1.0e3L, 1.0e305L, CLASS_NORMAL, 4)
	ULP1_NAMED(double, "__nv_lgamma (x < -23)", __nv_lgamma, ref_lgamma_neg(x), -200.0L, -23.0001L, CLASS_NORMAL, 4)
	ULP1_NAMED(double, "__nv_lgamma (-2.26 < x < 0)", __nv_lgamma, ref_lgamma_neg(x), -2.2637L, -1.0e-3L, CLASS_NORMAL, 4)
	ULP1_NAMED(double, "__nv_lgamma (roots region)", __nv_lgamma, ref_lgamma_neg(x), -23.0L, -2.27L, CLASS_NORMAL, 64)
	ULP1(double, __nv_lgamma, lgammal(x), -1.0e3L, 1.0e3L, CLASS_ZERO | CLASS_INF | CLASS_NAN | CLASS_SUBNORMAL, 4)
	{
		/* lgamma stays finite up to its true overflow threshold, 2.55998e305, and is inf beyond */
		const double first_inf = 0x1.754d9278b51a8p+1014;	/* from an 80-digit bisection */
		int bad = !(std::isfinite(__nv_lgamma(2.558e305)) && std::isfinite(__nv_lgamma(2.5599e305)) &&
		    std::isinf(__nv_lgamma(2.5601e305)) &&
		    ulp_error<double>(__nv_lgamma(2.558e305), lgammal(2.558e305L)) <= 4.0);
		/* the double below the cutoff is finite, the cutoff is not; the quad reference agrees */
		double below = std::nextafter(first_inf, 0.0);
		bad += !(std::isfinite(__nv_lgamma(below)) && std::isinf(__nv_lgamma(first_inf)));
		bad += !(lgammal((long double)below) < (long double)DBL_MAX + ldexpl(1.0L, 970) &&
		    lgammal((long double)first_inf) >= (long double)DBL_MAX + ldexpl(1.0L, 970));
		row_exact("lgamma near its overflow threshold", bad);
		/* known values of the Bessel functions of order 0 to 2 and the modified ones at 1, independent of the references */
		struct { double got, want; } k[] = {
			{__nv_j0(1.0), 0.7651976865579665514}, {__nv_j1(1.0), 0.4400505857449335160},
			{__nv_jn(2, 1.0), 0.1149034849319004804}, {__nv_y0(1.0), 0.08825696421567695798},
			{__nv_y1(1.0), -0.7812128213002887165}, {__nv_yn(2, 1.0), -1.650682606816254},
			{__nv_cyl_bessel_i0(1.0), 1.266065877752008336}, {__nv_cyl_bessel_i1(1.0), 0.5651591039924850272},
			{__nv_j0(10.0), -0.2459357644513483352}, {__nv_y0(10.0), 0.05567116728359939},
			{__nv_erf(0.5), 0.5204998778130465377}, {__nv_tgamma(0.5), 1.772453850905516027},
			{__nv_lgamma(0.5), 0.5723649429247000870}, {__nv_erfinv(0.5), 0.4769362762044698734}
		};
		bad = 0;
		for (auto &c : k)
			bad += fabs(c.got - c.want) > 4e-16 * fabs(c.want);
		row_exact("Bessel, erf, gamma at known values", bad);
	}
	ULP1(double, __nv_tgamma, tgammal(x), -170.0L, 171.62L, ALL_CLASSES, 10)
	ULP1_NAMED(double, "__nv_tgamma (0 < x < 1)", __nv_tgamma, tgammal(x), 1.0e-300L, 1.0L, CLASS_NORMAL, 10)
	ULP1_NAMED(double, "__nv_tgamma (near poles)", __nv_tgamma, tgammal(x), -10.0L, -1.0e-3L, CLASS_NORMAL, 10)
	ULP1(float, __nv_lgammaf, lgammal(x), -10.0L, 1.0e3L, ALL_CLASSES, 6)
	ULP1_NAMED(float, "__nv_lgammaf (x > 1e3)", __nv_lgammaf, lgammal(x), 1.0e3L, 3.0e38L, CLASS_NORMAL, 6)
	ULP1(float, __nv_tgammaf, tgammal(x), -38.0L, 35.0L, ALL_CLASSES, 5)
	{
		/* tgamma of the integers is the factorial, exactly rounded */
		int bad = 0;
		long double f = 1.0L;
		for (int n = 1; n <= 24; n++) {
			bad += __nv_tgamma((double)n) != (double)f;
			f *= n;
		}
		bad += !(__nv_tgamma(0.0) == INFINITY && __nv_tgamma(-0.0) == -INFINITY && std::isnan(__nv_tgamma(-3.0)) &&
		    std::isnan(__nv_tgamma(-INFINITY)) && __nv_tgamma(INFINITY) == INFINITY && __nv_lgamma(-3.0) == INFINITY &&
		    __nv_lgamma(1.0) == 0.0 && __nv_lgamma(2.0) == 0.0 && __nv_lgamma(0.0) == INFINITY && __nv_lgamma(-INFINITY) == INFINITY);
		row_exact("tgamma, lgamma (factorials and special values)", bad);
	}
	ULP1(double, __nv_j0, ref_j(0, x), -8.0L, 8.0L, CLASS_NORMAL | CLASS_ZERO, 7)
	ULP1(double, __nv_j1, ref_j(1, x), -8.0L, 8.0L, CLASS_NORMAL | CLASS_ZERO, 7)
	ULP1(double, __nv_y0, ref_y(0, x), 1.0e-3L, 8.0L, CLASS_NORMAL, 7)
	ULP1(double, __nv_y1, ref_y(1, x), 1.0e-3L, 8.0L, CLASS_NORMAL, 7)
	ABS1_NAMED(double, "__nv_j0 (|x| >= 8)", __nv_j0, ref_j(0, x), 8.0L, 1.0e6L, CLASS_NORMAL, 5.0e-12)
	ABS1_NAMED(double, "__nv_j1 (|x| >= 8)", __nv_j1, ref_j(1, x), 8.0L, 1.0e6L, CLASS_NORMAL, 5.0e-12)
	ABS1_NAMED(double, "__nv_y0 (x >= 8)", __nv_y0, ref_y(0, x), 8.0L, 1.0e6L, CLASS_NORMAL, 5.0e-12)
	ABS1_NAMED(double, "__nv_y1 (x >= 8)", __nv_y1, ref_y(1, x), 8.0L, 1.0e6L, CLASS_NORMAL, 5.0e-12)
	ULP1_NAMED(double, "__nv_y0 (small x)", __nv_y0, ref_y(0, x), 1.0e-300L, 1.0e-3L, CLASS_NORMAL, 7)
	ULP1_NAMED(double, "__nv_y1 (small x)", __nv_y1, ref_y(1, x), 1.0e-300L, 1.0e-3L, CLASS_NORMAL, 7)
	ULP1(double, __nv_j0, ref_j(0, x), -1.0L, 1.0L, CLASS_ZERO | CLASS_INF | CLASS_NAN | CLASS_SUBNORMAL, 7)
	ULP1(double, __nv_y0, ref_y(0, x), -1.0L, 1.0L, CLASS_ZERO | CLASS_INF | CLASS_NAN | CLASS_SUBNORMAL, 7)
	ULP1(double, __nv_cyl_bessel_i0, ref_i(0, x), -700.0L, 713.0L, ALL_CLASSES, 6)
	ULP1(double, __nv_cyl_bessel_i1, ref_i(1, x), -700.0L, 713.0L, ALL_CLASSES, 6)
	ULP1(float, __nv_cyl_bessel_i0f, ref_i(0, x), -89.0L, 89.0L, ALL_CLASSES, 6)
	ULP1(float, __nv_cyl_bessel_i1f, ref_i(1, x), -89.0L, 89.0L, ALL_CLASSES, 6)
	ULP1(float, __nv_j0f, ref_j(0, x), -8.0L, 8.0L, CLASS_NORMAL | CLASS_ZERO, 9)
	ULP1(float, __nv_j1f, ref_j(1, x), -8.0L, 8.0L, CLASS_NORMAL | CLASS_ZERO, 9)
	ULP1(float, __nv_y0f, ref_y(0, x), 1.0e-3L, 8.0L, CLASS_NORMAL, 9)
	ULP1(float, __nv_y1f, ref_y(1, x), 1.0e-3L, 8.0L, CLASS_NORMAL, 9)
	ABS1_NAMED(float, "__nv_j0f (|x| >= 8)", __nv_j0f, ref_j(0, x), 8.0L, 1.0e6L, CLASS_NORMAL, 2.2e-6)
	ABS1_NAMED(float, "__nv_y1f (x >= 8)", __nv_y1f, ref_y(1, x), 8.0L, 1.0e6L, CLASS_NORMAL, 2.2e-6)
	{
		/* jn and yn over orders and arguments: the absolute bounds of the API, both types */
		Rng rng(0xb5ULL);
		Worst wj, wy, wjf, wyf;
		for (int i = 0; i < 600; i++) {
			int n = 2 + (int)(rng.next() % 127);
			long double x = (rng.unit() * 150.0L) + 1.0e-3L;
			wj.note((double)fabsl(__nv_jn(n, (double)x) - ref_jn(n, (double)x)), x, n);
			wjf.note((double)fabsl((long double)__nv_jnf(n, (float)x) - ref_jn(n, (float)x)), x, n);
			long double xy = n * 1.5L + 1.0L + rng.unit() * 100.0L;
			wy.note((double)fabsl(__nv_yn(n, (double)xy) - ref_yn(n, (double)xy)), xy, n);
			wyf.note((double)fabsl((long double)__nv_ynf(n, (float)xy) - ref_yn(n, (float)xy)), xy, n);
		}
		row_worst("__nv_jn (absolute)", wj, 5.0e-12);
		row_worst("__nv_yn (absolute, x > 1.5 n)", wy, 5.0e-12);
		row_worst("__nv_jnf (absolute)", wjf, 2.2e-6);
		row_worst("__nv_ynf (absolute, x > 1.5 n)", wyf, 2.2e-6);
		int bad = 0;
		bad += !std::isnan(__nv_jn(-1, 1.0)) + !std::isnan(__nv_yn(-1, 1.0)) + !std::isnan(__nv_y0(-1.0)) + !std::isnan(__nv_y1(-0.5));
		bad += !(__nv_y0(0.0) == -INFINITY && __nv_y1(0.0) == -INFINITY && __nv_yn(5, 0.0) == -INFINITY);
		bad += !(__nv_j0(INFINITY) == 0 && __nv_y0(INFINITY) == 0 && __nv_jn(3, INFINITY) == 0 && __nv_yn(3, INFINITY) == 0);
		/* jn: far too small to be anything but zero, never NaN; huge orders return at once */
		bad += !(__nv_jn(2, 0x1p-540) == 0.0 && !std::signbit(__nv_jn(2, 0x1p-540)) && __nv_jn(INT_MAX, 1.0) == 0.0 &&
		    __nv_jn(INT_MAX, 100.0) == 0.0 && std::signbit(__nv_jn(3, -0x1p-540)) && __nv_jn(1000000, 10.0) == 0.0);
		/* jn of a huge argument takes the forward recurrence: no cast of x, no long loop */
		bad += !(std::isfinite(__nv_jn(2, 1e12)) && std::isfinite(__nv_jn(2, 1e300)) && std::isfinite(__nv_jn(2, DBL_MAX)) &&
		    std::fabs(__nv_jn(2, 1e12)) < 1e-5 && std::fabs(__nv_jn(2, DBL_MAX)) < 1e-100);
		bad += !(__nv_j0(0.0) == 1.0 && __nv_jn(0, 0.0) == 1.0 && __nv_jn(4, 0.0) == 0.0 && __nv_cyl_bessel_i0(0.0) == 1.0);
		bad += !(__nv_cyl_bessel_i0(INFINITY) == INFINITY && __nv_cyl_bessel_i1(-INFINITY) == -INFINITY);
		row_exact("Bessel special values", bad);
	}
}
