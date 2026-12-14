/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/erf.inc - erf, erfc, erfcx, erfinv, erfcinv, normcdf and normcdfinv in
 * double (Track #2433, S4b).  Documented bounds (CUDA Math API): erf 2, erfc
 * 5, erfcx 4, normcdf 5, erfinv 5, erfcinv 6, normcdfinv 8 ulp.
 *
 * Methods (public mathematics): for 0 <= x < 4, erf(x) = (2/sqrt(pi)) e^-x^2
 * S(x) with S the all-positive series sum 2^n x^(2n+1) / (2n+1)!! (Kummer's
 * form, so nothing cancels), and erfc = 1 - erf; from 4 on, the Laplace
 * continued fraction erfcx(x) = 1 / (x sqrt(pi) (1 + a1/(1 + a2/(1 + ...)))),
 * a_k = k / (2 x^2), evaluated backward, and erfc = e^-x^2 erfcx.  All of it
 * in double-double.  The inverse functions are Newton's method from
 * Winitzki's closed-form start (a = 0.147): on erf(z) = y for |y| < 1/2, and,
 * for the tails, on ln erfc(z) = ln q written with erfcx so that no quantity
 * underflows, which converges to full double-double accuracy in five steps.
 */

enum { CN_ERF_MAX_TERMS = 200, CN_ERFC_CF_TERMS = 80, CN_ERF_NEWTON_STEPS = 5 };
/* erf(x) is 1 to double precision from here; erfc(x) is zero from here. */
static const double CN_ERF_ONE = 6.0;
static const double CN_ERFC_ZERO = 27.3;
/* The series and the continued fraction meet here. */
static const double CN_ERF_SERIES_LIMIT = 4.0;
/* Past this, erfcx is 1 / (x sqrt(pi)) to double precision. */
static const double CN_ERFCX_ASYMPTOTIC = 0x1p28;
/* erfcx(-x) overflows below this. */
static const double CN_ERFCX_OVERFLOW = -26.7;
/* For erfcx(-x) = 2 exp(x^2) - erfcx(x): above this x^2 the subtracted term
 * (below 1 / (x sqrt(pi))) is far under one ulp of 2 exp(x^2), so the result
 * is exp(x^2 + ln 2) alone, and the overflow rules of exp apply to it. */
static const double CN_ERFCX_SQUARE_DIRECT = 709.0;
static const double CN_ERF_EPS = 0x1p-112;
/* Winitzki's constant for the start of the inverse. */
static const double CN_WINITZKI_A = 0.147;
/* erfinv(y) = y sqrt(pi) / 2 to double precision below this. */
static const double CN_ERFINV_LINEAR = 0x1p-60;

CN_INL cn_dd cn_erf_kummer_sum(cn_dd x)
{
	cn_dd two_x2 = cn_dd_scale(cn_dd_mul(x, x), 1);
	cn_dd term = x, sum = x;
	for (int n = 0; n < CN_ERF_MAX_TERMS; n++) {
		term = cn_dd_div(cn_dd_mul(term, two_x2), cn_dd_of(2.0 * n + 3.0));
		sum = cn_dd_add(sum, term);
		if (term.hi < sum.hi * CN_ERF_EPS)
			break;
	}
	return sum;
}

/* erf(x) for 0 <= x < 6, and e^-x^2 through *e. */
CN_INL cn_dd cn_erf_parts(cn_dd x, cn_dd *e)
{
	int k;
	cn_dd m = cn_exp_reduced(cn_dd_neg(cn_dd_mul(x, x)), &k);
	*e = cn_dd_scale(m, k);
	return cn_dd_mul(cn_dd_mul(CN_DD_2_OVER_SQRT_PI, *e), cn_erf_kummer_sum(x));
}

/* erfcx(x) for x >= 4 by the continued fraction. */
CN_INL cn_dd cn_erfcx_cf(cn_dd x)
{
	cn_dd inv_2x2 = cn_dd_div(cn_dd_of(0.5), cn_dd_mul(x, x));
	cn_dd t = cn_dd_of(1.0);
	for (int k = CN_ERFC_CF_TERMS; k >= 1; k--)
		t = cn_dd_add_d(cn_dd_div(cn_dd_mul_d(inv_2x2, (double)k), t), 1.0);
	return cn_dd_div(cn_dd_of(1.0), cn_dd_mul(cn_dd_mul(x, CN_DD_SQRT_PI), t));
}

/* erfc(x) = m 2^k for 0 <= x < 27.3. */
CN_INL cn_dd cn_erfc_scaled(cn_dd x, int *k)
{
	if (x.hi < CN_ERF_SERIES_LIMIT) {
		cn_dd e;
		*k = 0;
		return cn_dd_sub(cn_dd_of(1.0), cn_erf_parts(x, &e));
	}
	cn_dd m = cn_exp_reduced(cn_dd_neg(cn_dd_mul(x, x)), k);
	return cn_dd_mul(m, cn_erfcx_cf(x));
}

/* erfcx(x) for x >= 0 (finite, below 2^28). */
CN_INL cn_dd cn_erfcx_pos(cn_dd x)
{
	if (x.hi >= CN_ERF_SERIES_LIMIT)
		return cn_erfcx_cf(x);
	cn_dd e;
	cn_dd erfc = cn_dd_sub(cn_dd_of(1.0), cn_erf_parts(x, &e));
	return cn_dd_div(erfc, e);	/* erfc / e^-x^2 */
}

CN_FN double __nv_erf(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a) || a == 0.0)
		return a;
	if (ax >= CN_ERF_ONE)
		return __builtin_copysign(1.0, a);
	cn_dd e;
	return __builtin_copysign(cn_dd_value(cn_erf_parts(cn_dd_of(ax), &e)), a);
}

/* erfc(x) for 6 <= x < 27.3. */
CN_INL double cn_erfc_pos_value(cn_dd x)
{
	int k;
	cn_dd m = cn_erfc_scaled(x, &k);
	return cn_scalbn(cn_dd_value(m), k);
}

/* erfc of a double-double argument, as a double. */
CN_INL double cn_erfc_value(cn_dd x)
{
	bool neg = x.hi < 0.0;
	cn_dd ax = neg ? cn_dd_neg(x) : x;
	if (ax.hi >= CN_ERF_ONE)
		return neg ? 2.0 : (ax.hi >= CN_ERFC_ZERO ? 0.0 : cn_erfc_pos_value(ax));
	int k;
	cn_dd m = cn_erfc_scaled(ax, &k);
	if (!neg)
		return cn_scalbn(cn_dd_value(m), k);
	return cn_dd_value(cn_dd_sub(cn_dd_of(2.0), cn_dd_scale(m, k)));
}

CN_FN double __nv_erfc(double a)
{
	if (cn_isnan(a))
		return a;
	return cn_erfc_value(cn_dd_of(a));
}

CN_FN double __nv_erfcx(double a)
{
	if (cn_isnan(a))
		return a;
	if (a >= CN_ERFCX_ASYMPTOTIC)		/* 1 / (a sqrt(pi)), without forming the product */
		return cn_isinf(a) ? 0.0 : cn_dd_value(cn_dd_mul(cn_dd_div(cn_dd_of(1.0), cn_dd_of(a)),
		    cn_dd_scale(CN_DD_2_OVER_SQRT_PI, -1)));
	if (a >= 0.0)
		return cn_dd_value(cn_erfcx_pos(cn_dd_of(a)));
	if (a < CN_ERFCX_OVERFLOW)
		return __builtin_inf();
	/* erfcx(-x) = 2 e^(x^2) - erfcx(x) */
	cn_dd ex = cn_dd_of(a), x2 = cn_dd_mul(ex, ex);
	int k;
	cn_dd m = cn_exp_reduced(x2, &k);
	cn_dd twice = cn_dd_scale(cn_dd_scale(m, k), 1);
	if (x2.hi > CN_ERFCX_SQUARE_DIRECT)
		return cn_exp_dd_value(cn_dd_add(x2, CN_DD_LN2));
	return cn_dd_value(cn_dd_sub(twice, cn_erfcx_pos(cn_dd_neg(ex))));
}

CN_FN double __nv_normcdf(double a)
{
	if (cn_isnan(a))
		return a;
	if (cn_isinf(a))
		return a < 0.0 ? 0.0 : 1.0;
	cn_dd u = cn_dd_mul_d(CN_DD_INV_SQRT2, __builtin_fabs(a));	/* |a| / sqrt(2) */
	if (u.hi >= CN_ERFC_ZERO)
		return a < 0.0 ? 0.0 : 1.0;
	int k;
	cn_dd m = cn_erfc_scaled(u, &k);			/* erfc(u) = m 2^k */
	if (a <= 0.0)
		return cn_scalbn(cn_dd_value(m), k - 1);	/* erfc(|a|/sqrt 2) / 2 */
	return cn_dd_value(cn_dd_sub(cn_dd_of(1.0), cn_dd_scale(cn_dd_scale(m, k), -1)));
}

/* ---- the inverse functions ------------------------------------------------- */
/* Winitzki's start for erf(z) = y given ln(1 - y^2): z >= 0. */
CN_INL double cn_erfinv_start(double log1my2)
{
	double t = 2.0 / (CN_DD_PI.hi * CN_WINITZKI_A) + 0.5 * log1my2;
	return __builtin_sqrt(__builtin_sqrt(t * t - log1my2 / CN_WINITZKI_A) - t);
}

/* z >= 0 with erf(z) = y, for 0 <= y < 1/2 (y a double-double). */
CN_INL cn_dd cn_erfinv_small(cn_dd y)
{
	if (y.hi == 0.0)
		return y;
	double l = __nv_log1p(-y.hi * y.hi);
	cn_dd z = cn_dd_of(cn_erfinv_start(l));
	for (int i = 0; i < CN_ERF_NEWTON_STEPS; i++) {
		cn_dd e;
		cn_dd f = cn_dd_sub(cn_erf_parts(z, &e), y);
		z = cn_dd_sub(z, cn_dd_div(f, cn_dd_mul(CN_DD_2_OVER_SQRT_PI, e)));
	}
	return z;
}

/* z >= 0.47 with erfc(z) = q, for 0 < q <= 1/2: Newton on ln erfc(z) = ln q. */
CN_INL cn_dd cn_erfcinv_tail(cn_dd q)
{
	cn_dd ln_q = cn_log_dd_any(q);
	double l = cn_dd_value(ln_q) + cn_dd_value(cn_log_dd(cn_dd_sub(cn_dd_of(2.0), q)));	/* ln(q (2 - q)) */
	cn_dd z = cn_dd_of(cn_erfinv_start(l));
	for (int i = 0; i < CN_ERF_NEWTON_STEPS; i++) {
		cn_dd ex = cn_erfcx_pos(z);
		cn_dd g = cn_dd_sub(cn_dd_sub(cn_log_dd(ex), cn_dd_mul(z, z)), ln_q);
		z = cn_dd_add(z, cn_dd_mul(cn_dd_scale(cn_dd_mul(g, CN_DD_SQRT_PI), -1), ex));
	}
	return z;
}

/* erfcinv for 0 < q <= 1: z >= 0 with erfc(z) = q. */
CN_INL cn_dd cn_erfcinv_pos(cn_dd q)
{
	if (q.hi > 0.5)
		return cn_erfinv_small(cn_dd_sub(cn_dd_of(1.0), q));
	return cn_erfcinv_tail(q);
}

CN_FN double __nv_erfinv(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a) || ax > 1.0)
		return __builtin_nan("");
	if (ax == 1.0)
		return __builtin_copysign(__builtin_inf(), a);
	if (a == 0.0)
		return a;			/* the sign of a zero is kept */
	if (ax < CN_ERFINV_LINEAR)
		return cn_dd_value(cn_dd_mul_d(cn_dd_scale(CN_DD_SQRT_PI, -1), a));
	cn_dd z = ax < 0.5 ? cn_erfinv_small(cn_dd_of(ax)) : cn_erfcinv_pos(cn_two_sum(1.0, -ax));
	return __builtin_copysign(cn_dd_value(z), a);
}

CN_FN double __nv_erfcinv(double a)
{
	if (cn_isnan(a) || a < 0.0 || a > 2.0)
		return __builtin_nan("");
	if (a == 0.0)
		return __builtin_inf();
	if (a == 2.0)
		return -__builtin_inf();
	if (a == 1.0)
		return 0.0;
	if (a < 1.0)
		return cn_dd_value(cn_erfcinv_pos(cn_dd_of(a)));
	return -cn_dd_value(cn_erfcinv_pos(cn_two_sum(2.0, -a)));
}

CN_FN double __nv_normcdfinv(double a)
{
	if (cn_isnan(a) || a < 0.0 || a > 1.0)
		return __builtin_nan("");
	if (a == 0.0)
		return -__builtin_inf();
	if (a == 1.0)
		return __builtin_inf();
	double q = 2.0 * a;				/* exact */
	if (q == 1.0)
		return 0.0;
	if (q < 1.0)
		return -cn_dd_value(cn_dd_mul(CN_DD_SQRT2, cn_erfcinv_pos(cn_dd_of(q))));
	return cn_dd_value(cn_dd_mul(CN_DD_SQRT2, cn_erfcinv_pos(cn_two_sum(2.0, -q))));
}
