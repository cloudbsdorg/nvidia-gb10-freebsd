/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/trig.inc - sin, cos, tan, sincos, sinpi, cospi, sincospi, and the
 * inverse functions asin, acos, atan, atan2, in double (Track #2433, S4b).
 * Documented bounds (CUDA Math API): 2 ulp for all of them but sin, cos and
 * sincos (2), sinpi and cospi (2).  Method: Payne-Hanek reduction
 * (trig_reduce.inc), the sine and cosine series summed in double-double on
 * |r| <= pi/4, and one rounding; the inverse functions reduce atan by four
 * halvings atan(t) = 2 atan(t / (1 + sqrt(1 + t^2))) and sum its series in
 * double-double.
 */

enum { CN_SINCOS_TERMS = 17, CN_ATAN_TERMS = 14, CN_ATAN_HALVINGS = 4 };
/* Past this ratio of magnitudes atan2 returns the limit; below it the ratio
 * is formed in double-double. */
enum { CN_ATAN2_RATIO_BITS = 110 };
/* Below these |x| the inverse functions differ from their linear term by less
 * than half an ulp (asin, atan: x^3/6 and x^3/3 under 2^-54 x) or by a cube
 * under 2^-90 (acos). */
static const double CN_ASIN_ATAN_IDENTITY = 0x1p-27;
static const double CN_ACOS_LINEAR = 0x1p-30;

CN_INL cn_dd cn_sin_series(cn_dd r)
{
	cn_dd z = cn_dd_neg(cn_dd_mul(r, r));
	return cn_dd_mul(r, cn_dd_horner(CN_DD_INV_FACT_ODD, CN_SINCOS_TERMS, z));
}
CN_INL cn_dd cn_cos_series(cn_dd r)
{
	cn_dd z = cn_dd_neg(cn_dd_mul(r, r));
	return cn_dd_horner(CN_DD_INV_FACT_EVEN, CN_SINCOS_TERMS, z);
}

/* sin and cos of q pi/2 + r from the sine and cosine of r. */
CN_INL void cn_quadrant(int q, cn_dd sr, cn_dd cr, cn_dd *s, cn_dd *c)
{
	switch (q) {
	case 0: *s = sr; *c = cr; break;
	case 1: *s = cr; *c = cn_dd_neg(sr); break;
	case 2: *s = cn_dd_neg(sr); *c = cn_dd_neg(cr); break;
	default: *s = cn_dd_neg(cr); *c = sr; break;
	}
}

/* sin and cos of x = q pi/2 + r. */
CN_INL void cn_sincos_dd(double x, cn_dd *s, cn_dd *c)
{
	cn_dd r;
	int q = cn_trig_reduce(x, &r);
	cn_dd sr = cn_sin_series(r), cr = cn_cos_series(r);
	cn_quadrant(q, sr, cr, s, c);
}

CN_FN double __nv_sin(double a)
{
	if (cn_isnan(a) || cn_isinf(a))
		return __builtin_nan("");
	if (a == 0.0)
		return a;
	cn_dd s, c;
	cn_sincos_dd(a, &s, &c);
	return cn_dd_value(s);
}

CN_FN double __nv_cos(double a)
{
	if (cn_isnan(a) || cn_isinf(a))
		return __builtin_nan("");
	cn_dd sn, cs;
	cn_sincos_dd(a, &sn, &cs);
	return cn_dd_value(cs);
}

CN_FN void __nv_sincos(double a, double *sp, double *cp)
{
	if (cn_isnan(a) || cn_isinf(a)) {
		*sp = *cp = __builtin_nan("");
		return;
	}
	cn_dd sn, cs;
	cn_sincos_dd(a, &sn, &cs);		/* one reduction for both */
	*sp = a == 0.0 ? a : cn_dd_value(sn);
	*cp = cn_dd_value(cs);
}

CN_FN double __nv_tan(double a)
{
	if (cn_isnan(a) || cn_isinf(a))
		return __builtin_nan("");
	if (a == 0.0)
		return a;
	cn_dd s, c;
	cn_sincos_dd(a, &s, &c);
	return cn_dd_value(cn_dd_div(s, c));
}

/* ---- sinpi, cospi, sincospi ------------------------------------------------ */
/* x = n/2 + f exactly, with |f| <= 1/4: sets *r = pi f and returns n mod 4.
 * For |x| >= 2^53 every double is an even integer: n = 0, f = 0.  Below, 2x,
 * rint and x - n/2 are all exact, so the odd integers of [2^52, 2^53) get
 * their quadrant from n. */
CN_INL int cn_pi_reduce(double x, cn_dd *r)
{
	double ax = __builtin_fabs(x);
	if (ax >= CN_TWO_POW_53) {
		*r = cn_dd_of(0.0);
		return 0;
	}
	double n = __builtin_rint(x * 2.0);
	double f = x - n * 0.5;
	*r = cn_dd_mul_d(CN_DD_PI, f);
	long long ni = (long long)n;
	return (int)(ni & CN_PH_QUAD_MASK);
}

CN_INL void cn_sincospi_dd(double x, cn_dd *s, cn_dd *c)
{
	cn_dd r;
	int q = cn_pi_reduce(x, &r);
	cn_dd sr = cn_sin_series(r), cr = cn_cos_series(r);
	cn_quadrant(q, sr, cr, s, c);
}

/* The exact values: sinpi of an integer is a zero with the sign of x, cospi
 * of a half-integer is +0. */
CN_INL double cn_sinpi_value(double a, cn_dd s)
{
	double f = a - __builtin_rint(a);
	return (f == 0.0 || __builtin_fabs(a) >= CN_TWO_POW_53) ? __builtin_copysign(0.0, a) : cn_dd_value(s);
}
CN_INL double cn_cospi_value(double a, cn_dd cs)
{
	double f = __builtin_fabs(a) - __builtin_trunc(__builtin_fabs(a));
	return f == 0.5 ? 0.0 : cn_dd_value(cs);
}

CN_FN double __nv_sinpi(double a)
{
	if (cn_isnan(a) || cn_isinf(a))
		return __builtin_nan("");
	cn_dd s, c;
	cn_sincospi_dd(a, &s, &c);
	return cn_sinpi_value(a, s);
}
CN_FN double __nv_cospi(double a)
{
	if (cn_isnan(a) || cn_isinf(a))
		return __builtin_nan("");
	cn_dd s, c;
	cn_sincospi_dd(a, &s, &c);
	return cn_cospi_value(a, c);
}
CN_FN void __nv_sincospi(double a, double *sp, double *cp)
{
	if (cn_isnan(a) || cn_isinf(a)) {
		*sp = *cp = __builtin_nan("");
		return;
	}
	cn_dd s, c;
	cn_sincospi_dd(a, &s, &c);
	*sp = cn_sinpi_value(a, s);
	*cp = cn_cospi_value(a, c);
}

/* ---- the inverse functions ------------------------------------------------- */
/* atan of t >= 0 (double-double, any size up to 2^1000). */
CN_INL cn_dd cn_atan_dd(cn_dd t)
{
	if (t.hi > 1.0) {
		cn_dd inv = cn_dd_div(cn_dd_of(1.0), t);
		return cn_dd_sub(CN_DD_PI_2, cn_atan_dd(inv));
	}
	cn_dd a = t;
	for (int i = 0; i < CN_ATAN_HALVINGS; i++) {
		cn_dd root = cn_dd_sqrt(cn_dd_add_d(cn_dd_mul(a, a), 1.0));
		a = cn_dd_div(a, cn_dd_add_d(root, 1.0));
	}
	cn_dd z = cn_dd_neg(cn_dd_mul(a, a));
	cn_dd s = cn_dd_mul(a, cn_dd_horner(CN_DD_INV_ODD, CN_ATAN_TERMS, z));
	return cn_dd_scale(s, CN_ATAN_HALVINGS);
}

CN_FN double __nv_atan(double a)
{
	if (cn_isnan(a) || a == 0.0)
		return a;
	if (cn_isinf(a))
		return __builtin_copysign(CN_DD_PI_2.hi, a);
	if (__builtin_fabs(a) < CN_ASIN_ATAN_IDENTITY)
		return a;
	double r = cn_dd_value(cn_atan_dd(cn_dd_of(__builtin_fabs(a))));
	return __builtin_copysign(r, a);
}

/* sqrt((1 - x)(1 + x)) for |x| < 1, in double-double. */
CN_INL cn_dd cn_complement_root(double ax)
{
	cn_dd p = cn_dd_mul(cn_two_sum(1.0, -ax), cn_two_sum(1.0, ax));
	return cn_dd_sqrt(p);
}

CN_FN double __nv_asin(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a) || ax > 1.0)
		return __builtin_nan("");
	if (ax < CN_ASIN_ATAN_IDENTITY)
		return a;
	if (ax == 1.0)
		return __builtin_copysign(CN_DD_PI_2.hi, a);
	cn_dd t = cn_dd_div(cn_dd_of(ax), cn_complement_root(ax));
	return __builtin_copysign(cn_dd_value(cn_atan_dd(t)), a);
}

CN_FN double __nv_acos(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a) || ax > 1.0)
		return __builtin_nan("");
	if (a == 1.0)
		return 0.0;
	if (a == -1.0)
		return CN_DD_PI.hi;
	if (ax < CN_ACOS_LINEAR)	/* pi/2 - a - a^3/6: the cube is below 2^-90 */
		return cn_dd_value(cn_dd_sub(CN_DD_PI_2, cn_dd_of(a)));
	cn_dd root = cn_complement_root(ax);
	cn_dd ang = cn_atan_dd(cn_dd_div(root, cn_dd_of(ax)));	/* acos |a| */
	if (a < 0)
		ang = cn_dd_sub(CN_DD_PI, ang);
	return cn_dd_value(ang);
}

/* atan2: the C99 special cases, then the angle of the ratio. */
CN_FN double __nv_atan2(double y, double x)
{
	if (cn_isnan(x) || cn_isnan(y))
		return __builtin_nan("");
	double ay = __builtin_fabs(y), ax = __builtin_fabs(x);
	bool xneg = cn_signbit(x);
	if (ay == 0.0)
		return xneg ? __builtin_copysign(CN_DD_PI.hi, y) : y;
	if (ax == 0.0)
		return __builtin_copysign(CN_DD_PI_2.hi, y);
	if (cn_isinf(ax)) {
		if (cn_isinf(ay))
			return __builtin_copysign(xneg ? CN_DD_3PI_4.hi : CN_DD_PI_4.hi, y);
		return xneg ? __builtin_copysign(CN_DD_PI.hi, y) : __builtin_copysign(0.0, y);
	}
	if (cn_isinf(ay))
		return __builtin_copysign(CN_DD_PI_2.hi, y);
	int d = cn_ilogb_finite(ay) - cn_ilogb_finite(ax);
	cn_dd ang;
	if (d < -CN_ATAN2_RATIO_BITS) {		/* the ratio is the angle to 2^-220 */
		ang = cn_dd_of(ay / ax);
		if (xneg)
			ang = cn_dd_sub(CN_DD_PI, ang);
	} else if (d > CN_ATAN2_RATIO_BITS) {	/* pi/2 less the reciprocal ratio */
		ang = cn_dd_sub(CN_DD_PI_2, cn_dd_of(ax / ay));
		if (xneg)
			ang = cn_dd_sub(CN_DD_PI, ang);
	} else {
		int s = -cn_ilogb_finite(ay > ax ? ay : ax);
		cn_dd t = cn_dd_div(cn_dd_of(cn_scalbn(ay, s)), cn_dd_of(cn_scalbn(ax, s)));
		ang = cn_atan_dd(t);
		if (xneg)
			ang = cn_dd_sub(CN_DD_PI, ang);
	}
	return __builtin_copysign(cn_dd_value(ang), y);
}
