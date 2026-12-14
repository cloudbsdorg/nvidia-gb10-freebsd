/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/exp_log.inc - exp, exp2, exp10, expm1, log, log2, log10, log1p, pow and
 * powi in double (Track #2433, S4b).  Documented bounds (CUDA Math API): one
 * ulp for each of these except pow (2).  Method: the argument is reduced
 * exactly enough in double-double (exp: x = k ln 2 + r, |r| <= ln 2 / 2; log:
 * x = m 2^e, m in [sqrt(1/2), sqrt(2)), then the series of 2 atanh(s) with
 * s = (m - 1)/(m + 1)), the Taylor or atanh series is summed in
 * double-double, and one rounding gives the result.  Special values follow
 * C99 Annex F.
 */

/* Taylor terms of exp(r) for |r| <= 0.35: the next term is below 2^-103. */
enum { CN_EXP_TERMS = 24, CN_LOG_TERMS = 24, CN_EXPM1_SMALL_TERMS = 24 };
/* exp overflows above, and rounds to zero below, these arguments. */
static const double CN_EXP_OVERFLOW = 709.782712893384;
static const double CN_EXP_UNDERFLOW = -745.1332191019412;
/* The same bounds for 2^a (from a = 1024 it overflows; below -1075 it rounds
 * to zero) and for 10^a. */
static const double CN_EXP2_OVERFLOW = 1024.0;
static const double CN_EXP2_UNDERFLOW = -1075.0;
static const double CN_EXP10_OVERFLOW = 308.26;
static const double CN_EXP10_UNDERFLOW = -323.7;
/* Below this argument exp(a) < 2^-54: expm1(a) rounds to -1. */
static const double CN_EXPM1_MINUS_ONE = -38.0;
/* Below this magnitude expm1(a) and log1p(a) round to a. */
static const double CN_EXPM1_LINEAR = 0x1p-54;
static const double CN_LOG1P_LINEAR = 0x1p-54;

/* exp(x) as m 2^k with m a double-double in [0.7, 1.42]; x a double-double
 * with |x.hi| < 746. */
CN_INL cn_dd cn_exp_reduced(cn_dd x, int *k)
{
	double kd = __builtin_rint(x.hi * CN_DD_LOG2E.hi);
	*k = (int)kd;
	cn_dd r = cn_dd_sub(x, cn_dd_mul_d(CN_DD_LN2, kd));
	return cn_dd_horner(CN_DD_INV_FACT, CN_EXP_TERMS, r);
}

/* exp of a double-double, to a double, with the overflow and underflow rules. */
CN_INL double cn_exp_dd_value(cn_dd x)
{
	if (x.hi > CN_EXP_OVERFLOW + 1.0)
		return __builtin_inf();
	if (x.hi < CN_EXP_UNDERFLOW - 1.0)
		return 0.0;
	int k;
	cn_dd m = cn_exp_reduced(x, &k);
	return cn_scalbn(cn_dd_value(m), k);
}

CN_FN double __nv_exp(double a)
{
	if (cn_isnan(a))
		return a;
	if (a > CN_EXP_OVERFLOW)
		return __builtin_inf();
	if (a < CN_EXP_UNDERFLOW)
		return 0.0;
	return cn_exp_dd_value(cn_dd_of(a));
}

/* 2^x: the integer part is exact, only the fraction goes through the series. */
CN_FN double __nv_exp2(double a)
{
	if (cn_isnan(a))
		return a;
	if (a >= CN_EXP2_OVERFLOW)
		return __builtin_inf();
	if (a < CN_EXP2_UNDERFLOW)
		return 0.0;
	double k = __builtin_rint(a);
	cn_dd r = cn_dd_mul_d(CN_DD_LN2, a - k);		/* a - k is exact */
	cn_dd m = cn_dd_horner(CN_DD_INV_FACT, CN_EXP_TERMS, r);
	return cn_scalbn(cn_dd_value(m), (int)k);
}

CN_FN double __nv_exp10(double a)
{
	if (cn_isnan(a))
		return a;
	if (a > CN_EXP10_OVERFLOW)
		return __builtin_inf();
	if (a < CN_EXP10_UNDERFLOW)
		return 0.0;
	return cn_exp_dd_value(cn_dd_mul_d(CN_DD_LN10, a));
}

CN_FN double __nv_expm1(double a)
{
	if (cn_isnan(a))
		return a;
	if (a > CN_EXP_OVERFLOW)
		return __builtin_inf();
	if (a < CN_EXPM1_MINUS_ONE)
		return -1.0;
	if (__builtin_fabs(a) < CN_EXPM1_LINEAR)
		return a;
	if (__builtin_fabs(a) < 0.35) {		/* series without the leading one */
		cn_dd q = cn_dd_horner(CN_DD_INV_FACT + 1, CN_EXPM1_SMALL_TERMS, cn_dd_of(a));
		return cn_dd_value(cn_dd_mul_d(q, a));
	}
	int k;
	cn_dd m = cn_exp_reduced(cn_dd_of(a), &k);
	cn_dd e = cn_dd_scale(m, k);
	return cn_dd_value(cn_dd_add_d(e, -1.0));
}

/* 2 atanh(s) = 2 s (1 + s^2/3 + s^4/5 + ...) for |s| < 0.18. */
CN_INL cn_dd cn_atanh_series_twice(cn_dd s)
{
	cn_dd q = cn_dd_horner(CN_DD_INV_ODD, CN_LOG_TERMS, cn_dd_mul(s, s));
	return cn_dd_mul_d(cn_dd_mul(s, q), 2.0);
}

/* log of a positive finite double-double x = x.hi + x.lo: m, e and the log of
 * the mantissa, so that log x = e ln 2 + lm.  x.hi must be normal. */
CN_INL cn_dd cn_log_parts(cn_dd x, int *e)
{
	int ex = cn_ilogb_finite(x.hi);
	cn_dd m = cn_dd_scale(x, -ex);			/* [1, 2) */
	if (m.hi > CN_DD_SQRT2.hi) {			/* [sqrt(1/2), sqrt(2)) */
		m = cn_dd_scale(m, -1);
		ex++;
	}
	*e = ex;
	return cn_atanh_series_twice(cn_dd_div(cn_dd_add_d(m, -1.0), cn_dd_add_d(m, 1.0)));
}

CN_INL cn_dd cn_log_dd(cn_dd x)
{
	int e;
	cn_dd lm = cn_log_parts(x, &e);
	return cn_dd_add(cn_dd_mul_d(CN_DD_LN2, (double)e), lm);
}

/* log of a positive finite double x as e ln 2 + lm, with lm the double-double
 * log of the mantissa in [sqrt(1/2), sqrt(2)); a subnormal x is scaled up
 * first and its exponent corrected, so every caller handles it the same way. */
CN_INL cn_dd cn_log_split(double x, int *e)
{
	int adj = 0;
	if (cn_exp_field(x) == 0) {
		adj = CN_D_FRAC_BITS + 1;
		x = cn_scalbn(x, adj);
	}
	cn_dd lm = cn_log_parts(cn_dd_of(x), e);
	*e -= adj;
	return lm;
}

/* ln x for a positive finite double x, as a double-double. */
CN_INL cn_dd cn_log_double_dd(double x)
{
	int e;
	cn_dd lm = cn_log_split(x, &e);
	return cn_dd_add(cn_dd_mul_d(CN_DD_LN2, (double)e), lm);
}

/* ln x for a positive finite double-double: a subnormal hi has no lo to keep. */
CN_INL cn_dd cn_log_dd_any(cn_dd x)
{
	return cn_exp_field(x.hi) == 0 ? cn_log_double_dd(x.hi) : cn_log_dd(x);
}

/* The special values shared by log, log2 and log10; true when a is special
 * and *out holds the answer. */
CN_INL bool cn_log_special(double a, double *out)
{
	if (cn_isnan(a) || a < 0.0) {
		*out = __builtin_nan("");
		return true;
	}
	if (a == 0.0) {
		*out = -__builtin_inf();
		return true;
	}
	if (cn_isinf(a)) {
		*out = a;
		return true;
	}
	return false;
}

CN_FN double __nv_log(double a)
{
	double sp;
	if (cn_log_special(a, &sp))
		return sp;
	return cn_dd_value(cn_log_double_dd(a));
}

CN_FN double __nv_log2(double a)
{
	double sp;
	if (cn_log_special(a, &sp))
		return sp;
	int e;
	cn_dd lm = cn_log_split(a, &e);
	return cn_dd_value(cn_dd_add_d(cn_dd_mul(lm, CN_DD_LOG2E), (double)e));
}

CN_FN double __nv_log10(double a)
{
	double sp;
	if (cn_log_special(a, &sp))
		return sp;
	int e;
	cn_dd lm = cn_log_split(a, &e);
	return cn_dd_value(cn_dd_add(cn_dd_mul(lm, CN_DD_LOG10E), cn_dd_mul_d(CN_DD_LOG10_2, (double)e)));
}

/* log1p of a double-double t with t > -1: by the atanh series on
 * s = t / (2 + t) while t is small, else as the log of 1 + t. */
CN_INL cn_dd cn_log1p_dd(cn_dd t)
{
	if (__builtin_fabs(t.hi) < 0.25) {
		return cn_atanh_series_twice(cn_dd_div(t, cn_dd_add_d(t, 2.0)));
	}
	return cn_log_dd(cn_dd_add_d(t, 1.0));
}

CN_FN double __nv_log1p(double a)
{
	if (cn_isnan(a) || a < -1.0)
		return __builtin_nan("");
	if (a == -1.0)
		return -__builtin_inf();
	if (cn_isinf(a) || __builtin_fabs(a) < CN_LOG1P_LINEAR)
		return a;
	return cn_dd_value(cn_log1p_dd(cn_dd_of(a)));
}

/* ---- pow ------------------------------------------------------------------- */
enum cn_int_class { CN_NOT_INT, CN_EVEN_INT, CN_ODD_INT };

CN_INL cn_int_class cn_classify_int(double y)
{
	if (__builtin_fabs(y) >= CN_TWO_POW_53)
		return CN_EVEN_INT;
	if (__builtin_trunc(y) != y)
		return CN_NOT_INT;
	double h = y * 0.5;
	return __builtin_trunc(h) == h ? CN_EVEN_INT : CN_ODD_INT;
}

CN_FN double __nv_pow(double x, double y)
{
	if (y == 0.0 || x == 1.0)
		return 1.0;
	if (cn_isnan(x) || cn_isnan(y))
		return __builtin_nan("");
	cn_int_class yc = cn_classify_int(y);
	bool neg = cn_signbit(x) && yc == CN_ODD_INT;
	double ax = __builtin_fabs(x);
	if (cn_isinf(y)) {
		if (ax == 1.0)
			return 1.0;
		return ((ax < 1.0) == (y > 0.0)) ? 0.0 : __builtin_inf();
	}
	if (ax == 0.0 || cn_isinf(ax)) {
		bool small = (ax == 0.0) == (y > 0.0);
		double mag = small ? 0.0 : __builtin_inf();
		return neg ? -mag : mag;
	}
	if (cn_signbit(x) && yc == CN_NOT_INT)
		return __builtin_nan("");
	cn_dd lx = cn_log_double_dd(ax);
	double th = lx.hi * y;		/* decides overflow before the product can */
	double r;
	if (th > CN_EXP_OVERFLOW + 2.0)
		r = __builtin_inf();
	else if (th < CN_EXP_UNDERFLOW - 2.0)
		r = 0.0;
	else
		r = cn_exp_dd_value(cn_dd_mul_d(lx, y));
	return neg ? -r : r;
}

CN_FN double __nv_powi(double x, int n) { return __nv_pow(x, (double)n); }
