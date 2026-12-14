/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/basic.inc - the exact functions of the double library (Track #2433,
 * S4b): fabs, copysign, fmin, fmax, fdim, fma, the rounding to integral
 * values (ceil, floor, trunc, rint, nearbyint, round), llrint, llround,
 * fmod, remainder, remquo, frexp, ldexp, scalbn, modf, ilogb, logb,
 * nextafter, nan and the classification predicates.  Every result here is
 * exactly defined (error 0): the special values are the ones the CUDA Math
 * API lists for each function.  fmod, remainder and remquo are the
 * shift-and-subtract long division of the integer significands, so they are
 * exact for any ratio of exponents.
 */

enum { CN_QUO_BITS = 31, CN_NORMALISED_BIT = 52 };
static const int CN_ILOGB_INF = 0x7fffffff;
static const int CN_ILOGB_ZERO_NAN = -0x7fffffff - 1;

CN_FN double __nv_fabs(double a) { return __builtin_fabs(a); }
CN_FN double __nv_copysign(double a, double b) { return __builtin_copysign(a, b); }
CN_FN double __nv_fmax(double a, double b) { return __builtin_fmax(a, b); }
CN_FN double __nv_fmin(double a, double b) { return __builtin_fmin(a, b); }
CN_FN double __nv_fdim(double a, double b)
{
	if (cn_isnan(a) || cn_isnan(b))
		return __builtin_nan("");
	return a > b ? a - b : 0.0;
}
CN_FN double __nv_fma(double a, double b, double c) { return __builtin_fma(a, b, c); }

CN_FN double __nv_ceil(double a) { return __builtin_ceil(a); }
CN_FN double __nv_floor(double a) { return __builtin_floor(a); }
CN_FN double __nv_trunc(double a) { return __builtin_trunc(a); }
CN_FN double __nv_rint(double a) { return __builtin_rint(a); }
CN_FN double __nv_nearbyint(double a) { return __builtin_rint(a); }
/* Half away from zero: a - trunc(a) is exact, and the half is decided on it. */
CN_FN double __nv_round(double a)
{
	double t = __builtin_trunc(a), d = a - t;
	if (__builtin_fabs(d) >= 0.5)
		t += __builtin_copysign(1.0, a);
	return t;
}
CN_FN long long __nv_llrint(double a) { return __nvvm_d2ll_rn(a); }
CN_FN long long __nv_llround(double a) { return __nvvm_d2ll_rz(__nv_round(a)); }

/* The significand and exponent of a finite nonzero |x|: x = m 2^(e - 52)
 * with m in [2^52, 2^53). */
CN_INL cn_u64 cn_normal_significand(double x, int *e)
{
	cn_u64 frac = cn_bits(x) & CN_D_FRAC_MASK;
	int f = cn_exp_field(x);
	if (f != 0) {
		*e = f - CN_D_BIAS;
		return frac | (1ULL << CN_NORMALISED_BIT);
	}
	int shift = __builtin_clzll(frac) - (64 - CN_NORMALISED_BIT - 1);
	*e = CN_D_MIN_EXP - shift;
	return frac << shift;
}

/* ax mod ay for finite ax >= 0 and ay > 0, and the low bits of floor(ax / ay):
 * the long division of the significands, one quotient bit per exponent step. */
CN_INL double cn_fmod_core(double ax, double ay, cn_u32 *quo)
{
	*quo = 0;
	if (ax < ay)
		return ax;
	int ex, ey;
	cn_u64 mx = cn_normal_significand(ax, &ex), my = cn_normal_significand(ay, &ey);
	cn_u32 q = 0;
	for (int d = ex - ey; d >= 0; d--) {
		bool take = mx >= my;
		if (take)
			mx -= my;
		q = (q << 1) | (take ? 1u : 0u);
		if (d)
			mx <<= 1;
	}
	*quo = q;
	return cn_scalbn((double)mx, ey - CN_NORMALISED_BIT);
}

CN_FN double __nv_fmod(double a, double b)
{
	if (cn_isnan(a) || cn_isnan(b) || cn_isinf(a) || b == 0.0)
		return __builtin_nan("");
	double ax = __builtin_fabs(a), ay = __builtin_fabs(b);
	if (cn_isinf(ay) || ax == 0.0)
		return a;
	cn_u32 q;
	return __builtin_copysign(cn_fmod_core(ax, ay, &q), a);
}

/* remainder and the quotient bits: x - n y with n the integer nearest x/y,
 * ties to even. */
CN_INL double cn_remquo(double a, double b, int *quo)
{
	*quo = 0;
	if (cn_isnan(a) || cn_isnan(b) || cn_isinf(a) || b == 0.0)
		return __builtin_nan("");
	double ax = __builtin_fabs(a), ay = __builtin_fabs(b);
	if (cn_isinf(ay) || ax == 0.0)
		return a;
	cn_u32 q;
	double r = cn_fmod_core(ax, ay, &q);
	if (r > ay - r || (r == ay - r && (q & 1))) {
		r -= ay;
		q++;
	}
	int sq = (int)(q & ((1u << CN_QUO_BITS) - 1));
	*quo = (cn_signbit(a) != cn_signbit(b)) ? -sq : sq;
	return r == 0.0 ? __builtin_copysign(0.0, a) : (cn_signbit(a) ? -r : r);
}
CN_FN double __nv_remainder(double a, double b) { int q; return cn_remquo(a, b, &q); }
CN_FN double __nv_remquo(double a, double b, int *quo) { return cn_remquo(a, b, quo); }

CN_FN double __nv_frexp(double a, int *e)
{
	*e = 0;
	if (a == 0.0 || cn_isnan(a) || cn_isinf(a))
		return a;
	int ex = cn_ilogb_finite(a) + 1;
	*e = ex;
	return cn_scalbn(a, -ex);
}
CN_FN double __nv_scalbn(double a, int n) { return cn_scalbn(a, n); }
CN_FN double __nv_ldexp(double a, int n) { return cn_scalbn(a, n); }
CN_FN double __nv_modf(double a, double *ip)
{
	if (cn_isnan(a)) {
		*ip = a;
		return a;
	}
	double t = __builtin_trunc(a);
	*ip = t;
	return cn_isinf(a) ? __builtin_copysign(0.0, a) : __builtin_copysign(a - t, a);
}

CN_FN int __nv_ilogb(double a)
{
	if (cn_isnan(a) || a == 0.0)
		return CN_ILOGB_ZERO_NAN;
	if (cn_isinf(a))
		return CN_ILOGB_INF;
	return cn_ilogb_finite(a);
}
CN_FN double __nv_logb(double a)
{
	if (cn_isnan(a))
		return a;
	if (a == 0.0)
		return -__builtin_inf();
	if (cn_isinf(a))
		return __builtin_inf();
	return (double)cn_ilogb_finite(a);
}
CN_FN double __nv_nextafter(double a, double b)
{
	if (cn_isnan(a) || cn_isnan(b))
		return __builtin_nan("");
	if (a == b)
		return b;
	if (a == 0.0)
		return __builtin_copysign(cn_from_bits(1), b);
	cn_u64 bits = cn_bits(a);
	bool away = (a < b) == (a > 0.0);		/* toward larger magnitude */
	return cn_from_bits(away ? bits + 1 : bits - 1);
}
/* The payload tag does not select among the quiet NaNs here. */
CN_FN double __nv_nan(const signed char *tag) { (void)tag; return __builtin_nan(""); }

CN_FN int __nv_isnand(double a) { return cn_isnan(a); }
CN_FN int __nv_isinfd(double a) { return cn_isinf(a); }
CN_FN int __nv_isfinited(double a) { return !cn_isnan(a) && !cn_isinf(a); }
CN_FN int __nv_signbitd(double a) { return cn_signbit(a); }
