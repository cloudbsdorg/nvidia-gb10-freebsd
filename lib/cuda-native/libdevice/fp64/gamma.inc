/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/gamma.inc - lgamma and tgamma in double (Track #2433, S4b).
 * Documented bounds (CUDA Math API): lgamma 4 ulp outside [-23.0001, -2.2637]
 * (larger near the negative roots, where the result is a difference of
 * logarithms), tgamma 10 ulp.
 *
 * Method (public mathematics), all in double-double: log gamma of x >= 25 by
 * Stirling's series (x - 1/2) ln x - x + ln(2 pi)/2 + sum B(2k)/(2k(2k-1)
 * x^(2k-1)); of 2.5 < x < 25 by that series at x + n less the log of the
 * product x (x + 1) ... (x + n - 1); near the roots 1 and 2 by the Taylor
 * series log gamma(1 + e) = -g e + sum (-1)^k zeta(k) e^k / k (|e| <= 1/2),
 * which keeps the relative accuracy where the value is a tiny difference;
 * below 1/2 by log gamma(1 + x) - ln x; for negative x by the reflection
 * log gamma(x) = ln(pi / |sin(pi x)|) - log gamma(1 - x).  tgamma is the
 * exponential of that, with the sign of sin(pi x) for negative x.
 */

enum { CN_LGAMMA_ZETA_TERMS = 110, CN_STIRLING_TERMS = 16 };
/* Stirling's series is used from here; between this and 1/2 .. 5/2, shift up. */
static const double CN_STIRLING_MIN = 25.0;
static const double CN_GAMMA_NEAR_ROOT = 2.5;
static const double CN_GAMMA_HALF = 0.5;
static const double CN_GAMMA_ONE_HALF = 1.5;
/* the first double for which lgamma rounds to infinity (2.5599833278516387e305, found by
 * bisection in 80-digit arithmetic: the value of lgamma there is DBL_MAX plus half an
 * ulp or more, and not at the double below); tgamma overflows above 171.6243769563027. */
static const double CN_LGAMMA_OVERFLOW = 0x1.754d9278b51a8p+1014;
static const double CN_TGAMMA_OVERFLOW = 171.7;
/* log gamma(x) = -ln|x| to double precision for negative x this small. */
static const double CN_LGAMMA_TINY = 0x1p-60;

/* log gamma(1 + e) for |e| <= 1/2. */
CN_INL cn_dd cn_lgamma1p(cn_dd e)
{
	cn_dd tail = cn_dd_horner(CN_DD_LGAMMA_ZETA, CN_LGAMMA_ZETA_TERMS - 1, e);
	return cn_dd_sub(cn_dd_mul(cn_dd_mul(e, e), tail), cn_dd_mul(CN_DD_EULER_GAMMA, e));
}

/* log gamma(x) by Stirling's series, x >= 25. */
CN_INL cn_dd cn_lgamma_stirling(cn_dd x)
{
	cn_dd lnx = cn_log_dd(x);
	/* (x - 1/2) ln x - x as x (ln x - 1) - ln x / 2: no intermediate above the result */
	cn_dd head = cn_dd_sub(cn_dd_mul(x, cn_dd_add_d(lnx, -1.0)), cn_dd_scale(lnx, -1));
	cn_dd w = cn_dd_div(cn_dd_of(1.0), x);
	cn_dd series = cn_dd_mul(w, cn_dd_horner(CN_DD_STIRLING, CN_STIRLING_TERMS - 1, cn_dd_mul(w, w)));
	return cn_dd_add(cn_dd_add(head, CN_DD_HALF_LN_2PI), series);
}

/* log gamma(x) for x > 0 (double-double). */
CN_INL cn_dd cn_lgamma_pos(cn_dd x)
{
	if (x.hi >= CN_STIRLING_MIN)
		return cn_lgamma_stirling(x);
	if (x.hi >= CN_GAMMA_NEAR_ROOT) {
		int n = (int)__builtin_ceil(CN_STIRLING_MIN - x.hi);
		cn_dd prod = cn_dd_of(1.0);
		for (int i = 0; i < n; i++)
			prod = cn_dd_mul(prod, cn_dd_add_d(x, (double)i));
		return cn_dd_sub(cn_lgamma_stirling(cn_dd_add_d(x, (double)n)), cn_log_dd(prod));
	}
	if (x.hi > CN_GAMMA_ONE_HALF) {		/* log gamma(2 + e) = log gamma(1 + e) + ln(1 + e) */
		cn_dd e = cn_dd_add_d(x, -2.0);
		return cn_dd_add(cn_lgamma1p(e), cn_log1p_dd(e));
	}
	if (x.hi >= CN_GAMMA_HALF)
		return cn_lgamma1p(cn_dd_add_d(x, -1.0));
	return cn_dd_sub(cn_lgamma1p(x), cn_log_dd_any(x));	/* log gamma(1 + x) - ln x */
}

/* ln |gamma(x)| for negative x that is not an integer, and sign of gamma. */
CN_INL cn_dd cn_lgamma_negative(double x, bool *gamma_negative)
{
	cn_dd s, c;
	cn_sincospi_dd(x, &s, &c);
	*gamma_negative = s.hi < 0.0;
	cn_dd ln_pi = cn_log_dd(CN_DD_PI);
	cn_dd lg1mx = cn_lgamma_pos(cn_two_sum(1.0, -x));
	return cn_dd_sub(cn_dd_sub(ln_pi, cn_log_dd(cn_dd_abs(s))), lg1mx);
}

/* x <= 0 and an integer, or negative and below -2^53 (all integers there). */
CN_INL bool cn_gamma_pole(double x)
{
	return x <= 0.0 && (x == __builtin_trunc(x));
}

CN_FN double __nv_lgamma(double a)
{
	if (cn_isnan(a))
		return a;
	if (cn_isinf(a) || cn_gamma_pole(a))
		return __builtin_inf();
	if (a >= CN_LGAMMA_OVERFLOW)
		return __builtin_inf();
	if (a > 0.0)
		return cn_dd_value(cn_lgamma_pos(cn_dd_of(a)));
	if (a > -CN_LGAMMA_TINY)		/* -ln|x| - gamma x, the second term below 2^-58 of the first */
		return cn_dd_value(cn_dd_neg(cn_log_double_dd(-a)));
	bool neg;
	return cn_dd_value(cn_lgamma_negative(a, &neg));
}

CN_FN double __nv_tgamma(double a)
{
	if (cn_isnan(a))
		return a;
	if (a == 0.0)
		return __builtin_copysign(__builtin_inf(), a);
	if (cn_isinf(a))
		return a > 0.0 ? a : __builtin_nan("");
	if (cn_gamma_pole(a))
		return __builtin_nan("");
	if (a > CN_TGAMMA_OVERFLOW)
		return __builtin_inf();
	if (a > 0.0)
		return cn_exp_dd_value(cn_lgamma_pos(cn_dd_of(a)));
	bool neg;
	cn_dd lg = cn_lgamma_negative(a, &neg);
	double mag = cn_exp_dd_value(lg);
	return neg ? -mag : mag;
}
