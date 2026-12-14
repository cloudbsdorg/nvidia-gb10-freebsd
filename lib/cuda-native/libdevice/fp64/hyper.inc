/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/hyper.inc - sinh, cosh, tanh, asinh, acosh, atanh in double (Track
 * #2433, S4b).  Documented bounds (CUDA Math API): sinh 2, cosh 1, tanh 1,
 * asinh 3, acosh 3, atanh 2 ulp.  Method: below 0.35 the Taylor series of
 * sinh and cosh in double-double; above, exp(|x|) from exp_log.inc as a
 * double-double and sinh = (E - 1/E) / 2, cosh = (E + 1/E) / 2, tanh =
 * (E^2 - 1) / (E^2 + 1); the inverse functions are logarithms of
 * double-double arguments (log1p_dd), so there is no cancellation near zero.
 */

enum { CN_HYPER_TERMS = 17 };
static const double CN_HYPER_SERIES_LIMIT = 0.35;
/* cosh and sinh overflow above this; past EXP_ONLY the dropped e^-x is below 2^-110. */
static const double CN_COSH_OVERFLOW = 710.4758600739439;
static const double CN_HYPER_EXP_ONLY = 40.0;
/* tanh is 1 to double precision from here. */
static const double CN_TANH_ONE = 22.0;
/* asinh and acosh use log(2x) beyond this magnitude, where x^2 would overflow. */
static const double CN_LOG_FORM = 0x1p60;
/* The inverse functions are the identity below this magnitude. */
static const double CN_HYPER_IDENTITY = 0x1p-27;

CN_INL cn_dd cn_sinh_series(double x)
{
	return cn_dd_mul_d(cn_dd_horner(CN_DD_INV_FACT_ODD, CN_HYPER_TERMS, cn_two_prod(x, x)), x);
}
CN_INL cn_dd cn_cosh_series(double x)
{
	return cn_dd_horner(CN_DD_INV_FACT_EVEN, CN_HYPER_TERMS, cn_two_prod(x, x));
}

/* exp(ax) as a double-double, for 0 < ax < 40. */
CN_INL cn_dd cn_exp_dd_full(double ax)
{
	int k;
	cn_dd m = cn_exp_reduced(cn_dd_of(ax), &k);
	return cn_dd_scale(m, k);
}

CN_FN double __nv_sinh(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a) || cn_isinf(a) || a == 0.0 || ax < CN_HYPER_IDENTITY)
		return a;
	if (ax > CN_COSH_OVERFLOW)
		return __builtin_copysign(__builtin_inf(), a);
	double r;
	if (ax < CN_HYPER_SERIES_LIMIT) {
		r = cn_dd_value(cn_sinh_series(ax));
	} else if (ax >= CN_HYPER_EXP_ONLY) {
		r = cn_exp_dd_value(cn_dd_sub(cn_dd_of(ax), CN_DD_LN2));
	} else {
		cn_dd e = cn_exp_dd_full(ax);
		cn_dd inv = cn_dd_div(cn_dd_of(1.0), e);
		r = cn_dd_value(cn_dd_scale(cn_dd_sub(e, inv), -1));
	}
	return __builtin_copysign(r, a);
}

CN_FN double __nv_cosh(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a))
		return a;
	if (ax > CN_COSH_OVERFLOW)
		return __builtin_inf();
	if (ax < CN_HYPER_SERIES_LIMIT)
		return cn_dd_value(cn_cosh_series(ax));
	if (ax >= CN_HYPER_EXP_ONLY)
		return cn_exp_dd_value(cn_dd_sub(cn_dd_of(ax), CN_DD_LN2));
	cn_dd e = cn_exp_dd_full(ax);
	cn_dd inv = cn_dd_div(cn_dd_of(1.0), e);
	return cn_dd_value(cn_dd_scale(cn_dd_add(e, inv), -1));
}

CN_FN double __nv_tanh(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a) || a == 0.0)
		return a;
	if (ax >= CN_TANH_ONE)
		return __builtin_copysign(1.0, a);
	if (ax < CN_HYPER_IDENTITY)
		return a;
	double r;
	if (ax < CN_HYPER_SERIES_LIMIT) {
		r = cn_dd_value(cn_dd_div(cn_sinh_series(ax), cn_cosh_series(ax)));
	} else {
		cn_dd f = cn_exp_dd_full(2.0 * ax);
		r = cn_dd_value(cn_dd_div(cn_dd_add_d(f, -1.0), cn_dd_add_d(f, 1.0)));
	}
	return __builtin_copysign(r, a);
}

CN_FN double __nv_asinh(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a) || cn_isinf(a) || a == 0.0 || ax < CN_HYPER_IDENTITY)
		return a;
	cn_dd r;
	if (ax > CN_LOG_FORM) {
		r = cn_dd_add(cn_log_dd(cn_dd_of(ax)), CN_DD_LN2);
	} else {
		/* log1p(ax + ax^2 / (1 + sqrt(1 + ax^2))) */
		cn_dd sq = cn_two_prod(ax, ax);
		cn_dd root = cn_dd_sqrt(cn_dd_add_d(sq, 1.0));
		cn_dd t = cn_dd_add_d(cn_dd_div(sq, cn_dd_add_d(root, 1.0)), ax);
		r = cn_log1p_dd(t);
	}
	return __builtin_copysign(cn_dd_value(r), a);
}

CN_FN double __nv_acosh(double a)
{
	if (cn_isnan(a) || a < 1.0)
		return __builtin_nan("");
	if (a == 1.0)
		return 0.0;
	if (cn_isinf(a))
		return a;
	if (a > CN_LOG_FORM)
		return cn_dd_value(cn_dd_add(cn_log_dd(cn_dd_of(a)), CN_DD_LN2));
	/* log1p((a - 1) + sqrt((a - 1)(a + 1))) */
	cn_dd am1 = cn_two_sum(a, -1.0), ap1 = cn_two_sum(a, 1.0);
	cn_dd t = cn_dd_add(am1, cn_dd_sqrt(cn_dd_mul(am1, ap1)));
	return cn_dd_value(cn_log1p_dd(t));
}

CN_FN double __nv_atanh(double a)
{
	double ax = __builtin_fabs(a);
	if (cn_isnan(a) || ax > 1.0)
		return __builtin_nan("");
	if (ax == 1.0)
		return __builtin_copysign(__builtin_inf(), a);
	if (ax < CN_HYPER_IDENTITY)
		return a;
	/* 0.5 log1p(2 ax / (1 - ax)) */
	cn_dd t = cn_dd_div(cn_dd_of(2.0 * ax), cn_two_sum(1.0, -ax));
	cn_dd r = cn_dd_scale(cn_log1p_dd(t), -1);
	return __builtin_copysign(cn_dd_value(r), a);
}
