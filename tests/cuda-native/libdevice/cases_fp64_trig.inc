/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_fp64_trig.inc - the trigonometric and inverse trigonometric
 * functions in double against a quad precision reference, at the bounds of
 * the CUDA Math API (sin, cos, tan, asin, acos, atan, atan2: 2 ulp; sinpi,
 * cospi: 2 ulp), over small, medium, huge and near-multiple arguments.
 */

#include "libdevice/rows.h"

static const long double kPiL = 3.14159265358979323846264338327950288L;

/* sin(pi x) and cos(pi x) without the error of a rounded pi: x = n/2 + f is
 * exact in quad precision, so only the small angle pi f is approximated. */
static long double ref_pi_trig(long double x, bool want_sin)
{
	if (!std::isfinite((double)x))
		return want_sin ? sinl(x) : cosl(x);	/* nan */
	long double n = rintl(2 * x), f = x - n / 2;
	int q = (int)(fmodl(fabsl(n), 4.0L));
	if (n < 0 && q)
		q = 4 - q;
	long double s = sinl(kPiL * f), c = cosl(kPiL * f);
	long double sr, cr;
	switch (q) {
	case 0: sr = s; cr = c; break;
	case 1: sr = c; cr = -s; break;
	case 2: sr = -s; cr = -c; break;
	default: sr = -c; cr = s; break;
	}
	return want_sin ? sr : cr;
}

static void run_fp64_trig()
{
	using namespace ld;
	ULP1(double, __nv_sin, sinl(x), -1.0e6L, 1.0e6L, ALL_CLASSES, 2)
	ULP1(double, __nv_cos, cosl(x), -1.0e6L, 1.0e6L, ALL_CLASSES, 2)
	ULP1(double, __nv_tan, tanl(x), -1.0e6L, 1.0e6L, ALL_CLASSES, 2)
	ULP1_NAMED(double, "__nv_sin (small)", __nv_sin, sinl(x), -1.0L, 1.0L, CLASS_NORMAL, 2)
	ULP1_NAMED(double, "__nv_cos (small)", __nv_cos, cosl(x), -1.0L, 1.0L, CLASS_NORMAL, 2)
	ULP1_NAMED(double, "__nv_tan (small)", __nv_tan, tanl(x), -1.5L, 1.5L, CLASS_NORMAL, 2)
	ULP1_NAMED(double, "__nv_sin (huge)", __nv_sin, sinl(x), -1.0e300L, 1.0e300L, CLASS_NORMAL | CLASS_LARGE, 2)
	ULP1_NAMED(double, "__nv_cos (huge)", __nv_cos, cosl(x), -1.0e300L, 1.0e300L, CLASS_NORMAL | CLASS_LARGE, 2)
	ULP1_NAMED(double, "__nv_tan (huge)", __nv_tan, tanl(x), -1.0e300L, 1.0e300L, CLASS_NORMAL | CLASS_LARGE, 2)
	/* near multiples of pi/2, where the reduction loses everything it can */
	{
		Rng rng(0x13198a2e03707344ULL);
		Worst ws, wc, wt;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			long double k = (long double)(int64_t)(rng.next() >> (rng.next() % 50 + 12));
			double x = (double)(k * kPiL / 2) + (double)(rng.unit() - 0.5L) * (double)ldexpl(1.0L, -(int)(rng.next() % 40));
			ws.note(ulp_error<double>(__nv_sin(x), sinl((long double)x)), x);
			wc.note(ulp_error<double>(__nv_cos(x), cosl((long double)x)), x);
			wt.note(ulp_error<double>(__nv_tan(x), tanl((long double)x)), x);
		}
		row_worst("__nv_sin (near k pi/2)", ws, 2);
		row_worst("__nv_cos (near k pi/2)", wc, 2);
		row_worst("__nv_tan (near k pi/2)", wt, 2);
	}
	ULP1(double, __nv_sinpi, ref_pi_trig(x, true), -1.0e3L, 1.0e3L, ALL_CLASSES, 2)
	ULP1(double, __nv_cospi, ref_pi_trig(x, false), -1.0e3L, 1.0e3L, ALL_CLASSES, 2)
	ULP1_NAMED(double, "__nv_sinpi (small)", __nv_sinpi, ref_pi_trig(x, true), -1.0L, 1.0L, CLASS_NORMAL, 2)
	ULP1_NAMED(double, "__nv_cospi (small)", __nv_cospi, ref_pi_trig(x, false), -1.0L, 1.0L, CLASS_NORMAL, 2)
	{
		/* integers and half-integers are exact */
		int bad = 0;
		for (int k = -40; k <= 40; k++) {
			double s = __nv_sinpi((double)k), c = __nv_cospi((double)k + 0.5);
			bad += !(s == 0 && std::signbit(s) == (k < 0));
			bad += !(c == 0);
			bad += !(__nv_cospi((double)k) == (k % 2 ? -1.0 : 1.0));
			bad += !(__nv_sinpi((double)k + 0.5) == (k % 2 ? -1.0 : 1.0));
		}
		row_exact("__nv_sinpi/cospi (exact values)", bad);
	}
	{
		/* the odd and even integers near 2^52 and 2^53, where a double is an integer */
		const double big[] = {4503599627370496.0, 4503599627370497.0, 4503599627370498.0, 9007199254740991.0,
		    9007199254740992.0, 1.0e300};
		const double cos_want[] = {1.0, -1.0, 1.0, -1.0, 1.0, 1.0};
		int bad = 0;
		for (int i = 0; i < 6; i++) {
			double s, c;
			__nv_sincospi(big[i], &s, &c);
			bad += !(__nv_cospi(big[i]) == cos_want[i] && c == cos_want[i] && s == 0 && __nv_sinpi(-big[i]) == 0 && std::signbit(__nv_sinpi(-big[i])));
		}
		row_exact("__nv_cospi, __nv_sincospi (integers near 2^52)", bad);
	}
	{
		/* sincos and sincospi are the separate functions, in the right slots */
		Rng rng(0x7a11ULL);
		int bad = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			double x = (double)((rng.unit() - 0.5L) * ldexpl(1.0L, (int)(rng.next() % 40) - 10)), s, c, sp, cp;
			__nv_sincos(x, &s, &c);
			__nv_sincospi(x, &sp, &cp);
			bad += !same_value(s, __nv_sin(x)) || !same_value(c, __nv_cos(x));
			bad += !same_value(sp, __nv_sinpi(x)) || !same_value(cp, __nv_cospi(x));
			bad += same_value(s, c) && s != 0;
		}
		row_exact("__nv_sincos, __nv_sincospi", bad);
	}
	{
		/* odd functions keep the sign of a zero argument, as the C library does */
		int bad = 0;
		const double z = -0.0;
		bad += !(std::signbit(__nv_sin(z)) && std::signbit(__nv_tan(z)) && std::signbit(__nv_asin(z)) && std::signbit(__nv_atan(z)));
		bad += !(std::signbit(__nv_sinh(z)) && std::signbit(__nv_tanh(z)) && std::signbit(__nv_asinh(z)) && std::signbit(__nv_atanh(z)));
		bad += !(std::signbit(__nv_cbrt(z)) && std::signbit(__nv_expm1(z)) && std::signbit(__nv_log1p(z)) && std::signbit(__nv_sinpi(z)));
		bad += std::signbit(__nv_cos(z)) + std::signbit(__nv_cosh(z));
		row_exact("odd functions of -0.0 (the sign of a zero)", bad);
	}
	ULP1(double, __nv_asin, asinl(x), -1.0L, 1.0L, ALL_CLASSES, 2)
	ULP1(double, __nv_acos, acosl(x), -1.0L, 1.0L, ALL_CLASSES, 2)
	ULP1(double, __nv_atan, atanl(x), -1.0e3L, 1.0e3L, ALL_CLASSES, 2)
	ULP1_NAMED(double, "__nv_atan (wide)", __nv_atan, atanl(x), 1.0e-300L, 1.0e300L, CLASS_NORMAL, 2)
	ULP1_NAMED(double, "__nv_asin (near 1)", __nv_asin, asinl(x), 0.999L, 1.0L, CLASS_NORMAL, 2)
	ULP1_NAMED(double, "__nv_acos (near 1)", __nv_acos, acosl(x), 0.999L, 1.0L, CLASS_NORMAL, 2)
	ULP1_NAMED(double, "__nv_acos (negative)", __nv_acos, acosl(x), -1.0L, -0.001L, CLASS_NORMAL, 2)
	ULP2(double, __nv_atan2, atan2l(x, y), -1.0e3L, 1.0e3L, ALL_CLASSES, -1.0e3L, 1.0e3L, 2)
	ULP2_NAMED(double, "__nv_atan2 (wide ratio)", __nv_atan2, atan2l(x, y), 1.0e-300L, 1.0e300L, CLASS_NORMAL, -1.0e300L, 1.0e300L, 2)
}
