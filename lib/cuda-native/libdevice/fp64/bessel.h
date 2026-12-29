/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/bessel.h - j0, j1, jn, y0, y1, yn, cyl_bessel_i0 and cyl_bessel_i1 in
 * double.  Documented bounds (CUDA Math API, double):
 * j0, j1, y0, y1 7 ulp for |x| < 8 and an absolute error 5e-12 beyond; jn
 * and yn an absolute error 5e-12 (jn at n = 128, yn for |x| > 1.5 n);
 * cyl_bessel_i0 and i1 6 ulp.
 *
 * Methods (public mathematics), in double-double: the power series of J0, J1
 * and the logarithmic series of Y0, Y1 (Abramowitz and Stegun 9.1.10, 9.1.11,
 * 9.1.13) for x <= 25; Hankel's asymptotic expansion
 * J = sqrt(2 / (pi x)) (P cos chi - Q sin chi), Y = sqrt(2 / (pi x)) (P sin
 * chi + Q cos chi) beyond, with chi = x - (nu/2 + 1/4) pi expanded as
 * sin x and cos x so that the argument reduction is the exact one of the
 * trigonometric functions; jn by forward recurrence while x > n and by
 * Miller's backward recurrence (normalised by J0 + 2 J2 + 2 J4 + ... = 1)
 * below; yn by forward recurrence; I0 and I1 by their positive power series,
 * and for x > 40 by the exponential asymptotic series.
 */

enum { CN_BESSEL_MAX_TERMS = 220, CN_HANKEL_MAX_TERMS = 60, CN_MILLER_PAD = 40, CN_I_ASYMPTOTIC_TERMS = 80 };
/* The terms of the Hankel series cycle with k mod 4: which of the sums P and
 * Q a term joins, and with which sign. */
enum {
	CN_HANKEL_PHASE_P_ADD,		/* k = 0 mod 4: P += t */
	CN_HANKEL_PHASE_Q_ADD,		/* k = 1 mod 4: Q += t */
	CN_HANKEL_PHASE_P_SUB,		/* k = 2 mod 4: P -= t */
	CN_HANKEL_PHASE_Q_SUB,		/* k = 3 mod 4: Q -= t */
	CN_HANKEL_PHASE_COUNT
};
static const double CN_BESSEL_SERIES_LIMIT = 25.0;
static const double CN_BESSEL_I_SERIES_LIMIT = 40.0;
static const double CN_BESSEL_I_OVERFLOW = 713.99;
static const double CN_BESSEL_EPS = 0x1p-112;
/* The asymptotic series of I0 and I1 stops when a term is below this. */
static const double CN_I_ASYMPTOTIC_EPS = 0x1p-110;
/* jn(n, x) is zero in double when n * log2(x) is below minus this. */
static const double CN_JN_UNDERFLOW_BITS = 1080.0;
static const double CN_INV_E = 0.36787944117144233;
/* Below this x, Y1(x) is -2 / (pi x) to double precision. */
static const double CN_Y1_POLE_ONLY = 0x1p-60;
/* Miller's recurrence is rescaled when a value passes this. */
static const double CN_MILLER_RESCALE = 1.0e100;
static const double CN_MILLER_RESCALE_BY = 1.0e-100;
/* the largest magnitude the forward recurrence of Y may reach: past it the result is -inf. */
static const double CN_BESSEL_BIG = 1.7e308;

/* The series terms of J0: t_k = (-1)^k z^k / (k!)^2, z = x^2/4, summed; with
 * want_y the weighted sum of H_k t_k as well. */
struct cn_j0_parts {
	cn_dd j, hsum;
};
CN_INL cn_j0_parts cn_j0_series(cn_dd x, bool want_h)
{
	cn_dd z = cn_dd_scale(cn_dd_mul(x, x), -2);
	cn_dd t = cn_dd_of(1.0), sum = t, h = cn_dd_of(0.0), hsum = cn_dd_of(0.0);
	for (int k = 1; k < CN_BESSEL_MAX_TERMS; k++) {
		t = cn_dd_neg(cn_dd_div(cn_dd_mul(t, z), cn_dd_of((double)k * k)));
		sum = cn_dd_add(sum, t);
		if (want_h) {
			h = cn_dd_add(h, cn_dd_div(cn_dd_of(1.0), cn_dd_of((double)k)));
			hsum = cn_dd_add(hsum, cn_dd_mul(h, t));
		}
		if ((double)k > x.hi && __builtin_fabs(t.hi) < __builtin_fabs(sum.hi) * CN_BESSEL_EPS)
			break;
	}
	cn_j0_parts r = {sum, hsum};
	return r;
}

/* J1 series: u_k = (-1)^k (x/2)^(2k+1) / (k! (k+1)!); j = sum u_k and
 * hsum = sum u_k (H_k + H_(k+1)). */
CN_INL cn_j0_parts cn_j1_series(cn_dd x, bool want_h)
{
	cn_dd half = cn_dd_scale(x, -1), z = cn_dd_mul(half, half);
	cn_dd u = half, sum = u, hk = cn_dd_of(0.0), hk1 = cn_dd_of(1.0);
	cn_dd hsum = cn_dd_mul(u, hk1);
	for (int k = 1; k < CN_BESSEL_MAX_TERMS; k++) {
		u = cn_dd_neg(cn_dd_div(cn_dd_mul(u, z), cn_dd_of((double)k * (k + 1))));
		sum = cn_dd_add(sum, u);
		if (want_h) {
			hk = hk1;
			hk1 = cn_dd_add(hk1, cn_dd_div(cn_dd_of(1.0), cn_dd_of((double)(k + 1))));
			hsum = cn_dd_add(hsum, cn_dd_mul(u, cn_dd_add(hk, hk1)));
		}
		if ((double)k > x.hi && __builtin_fabs(u.hi) < __builtin_fabs(sum.hi) * CN_BESSEL_EPS)
			break;
	}
	cn_j0_parts r = {sum, hsum};
	return r;
}

/* Hankel's P and Q for order nu (mu = 4 nu^2), x >= 25. */
CN_INL void cn_hankel_pq(double mu, double x, double *p, double *q)
{
	double t = 1.0, sp = 1.0, sq = 0.0, last = 1.0;
	for (int k = 1; k < CN_HANKEL_MAX_TERMS; k++) {
		double odd = 2.0 * k - 1.0;
		t *= (mu - odd * odd) / (8.0 * k * x);
		if (__builtin_fabs(t) > last)	/* the asymptotic series has started to diverge */
			break;
		last = __builtin_fabs(t);
		int phase = k % CN_HANKEL_PHASE_COUNT;
		if (phase == CN_HANKEL_PHASE_Q_ADD)
			sq += t;
		else if (phase == CN_HANKEL_PHASE_P_SUB)
			sp -= t;
		else if (phase == CN_HANKEL_PHASE_Q_SUB)
			sq -= t;
		else
			sp += t;
		if (last < 0x1p-60)
			break;
	}
	*p = sp;
	*q = sq;
}

/* sqrt(1 / (pi x)) = (1 / sqrt(pi)) / sqrt(x) as a double-double, x >= 25;
 * written so that nothing overflows for the largest x. */
CN_INL cn_dd cn_hankel_scale(double x)
{
	cn_dd inv_sqrt_pi = cn_dd_scale(CN_DD_2_OVER_SQRT_PI, -1);
	return cn_dd_div(inv_sqrt_pi, cn_dd_sqrt(cn_dd_of(x)));
}

/* J0, Y0, J1, Y1 for x > 25 by the expansion: *j and *y. */
CN_INL void cn_hankel(int order, double x, double *j, double *y)
{
	cn_dd s, c;
	cn_sincos_dd(x, &s, &c);
	double p, q;
	cn_hankel_pq(order ? 4.0 : 0.0, x, &p, &q);
	cn_dd sum = cn_dd_add(s, c), diff = cn_dd_sub(s, c);	/* s + c, s - c */
	cn_dd k = cn_hankel_scale(x);
	cn_dd jv, yv;
	if (order == 0) {		/* chi = x - pi/4 */
		jv = cn_dd_sub(cn_dd_mul_d(sum, p), cn_dd_mul_d(diff, q));
		yv = cn_dd_add(cn_dd_mul_d(diff, p), cn_dd_mul_d(sum, q));
	} else {			/* chi = x - 3 pi/4 */
		jv = cn_dd_add(cn_dd_mul_d(diff, p), cn_dd_mul_d(sum, q));
		yv = cn_dd_sub(cn_dd_mul_d(diff, q), cn_dd_mul_d(sum, p));
	}
	*j = cn_dd_value(cn_dd_mul(k, jv));
	*y = cn_dd_value(cn_dd_mul(k, yv));
}

/* The four functions of x > 0 as double-doubles where the series is used. */
CN_INL cn_dd cn_ln_half_x_plus_gamma(cn_dd x)
{
	return cn_dd_add(cn_dd_sub(cn_log_dd_any(x), CN_DD_LN2), CN_DD_EULER_GAMMA);
}
CN_INL cn_dd cn_two_over_pi(void) { return CN_DD_2_OVER_PI; }

CN_INL cn_dd cn_j0_dd(double x)
{
	double j, y;
	if (x > CN_BESSEL_SERIES_LIMIT) {
		cn_hankel(0, x, &j, &y);
		return cn_dd_of(j);
	}
	return cn_j0_series(cn_dd_of(x), false).j;
}
CN_INL cn_dd cn_j1_dd(double x)
{
	double j, y;
	if (x > CN_BESSEL_SERIES_LIMIT) {
		cn_hankel(1, x, &j, &y);
		return cn_dd_of(j);
	}
	return cn_j1_series(cn_dd_of(x), false).j;
}
CN_INL cn_dd cn_y0_dd(double x)
{
	double j, y;
	if (x > CN_BESSEL_SERIES_LIMIT) {
		cn_hankel(0, x, &j, &y);
		return cn_dd_of(y);
	}
	cn_j0_parts p = cn_j0_series(cn_dd_of(x), true);
	cn_dd main = cn_dd_mul(cn_ln_half_x_plus_gamma(cn_dd_of(x)), p.j);
	return cn_dd_mul(cn_two_over_pi(), cn_dd_sub(main, p.hsum));
}
CN_INL cn_dd cn_y1_dd(double x)
{
	double j, y;
	if (x > CN_BESSEL_SERIES_LIMIT) {
		cn_hankel(1, x, &j, &y);
		return cn_dd_of(y);
	}
	if (x < CN_Y1_POLE_ONLY)		/* -2 / (pi x) alone: the rest is below 2^-60 of it; may overflow to -inf */
		return cn_dd_of(-CN_DD_2_OVER_PI.hi / x);
	cn_dd xd = cn_dd_of(x);
	cn_j0_parts p = cn_j1_series(xd, true);
	cn_dd pole = cn_dd_div(cn_two_over_pi(), xd);			/* 2 / (pi x) */
	cn_dd logterm = cn_dd_mul(cn_dd_mul(cn_two_over_pi(), cn_ln_half_x_plus_gamma(xd)), p.j);
	cn_dd hterm = cn_dd_mul(cn_dd_scale(cn_two_over_pi(), -1), p.hsum);	/* (1/pi) sum */
	return cn_dd_sub(cn_dd_sub(logterm, pole), hterm);
}

/* The special values of the second kind: y(NaN) NaN, y(x < 0) NaN, y(0) -inf,
 * y(+inf) 0.  Returns true when *out holds the answer. */
CN_INL bool cn_bessel_y_special(double x, double *out)
{
	if (cn_isnan(x) || x < 0.0) {
		*out = __builtin_nan("");
		return true;
	}
	if (x == 0.0) {
		*out = -__builtin_inf();
		return true;
	}
	if (cn_isinf(x)) {
		*out = 0.0;
		return true;
	}
	return false;
}

CN_FN double __nv_j0(double a)
{
	if (cn_isnan(a))
		return a;
	if (cn_isinf(a))
		return 0.0;
	return cn_dd_value(cn_j0_dd(__builtin_fabs(a)));
}
CN_FN double __nv_j1(double a)
{
	if (cn_isnan(a) || a == 0.0)
		return a;
	if (cn_isinf(a))
		return __builtin_copysign(0.0, a);
	double r = cn_dd_value(cn_j1_dd(__builtin_fabs(a)));
	return cn_signbit(a) ? -r : r;		/* J1 is odd; its own sign varies */
}
CN_FN double __nv_y0(double a)
{
	double sp;
	return cn_bessel_y_special(a, &sp) ? sp : cn_dd_value(cn_y0_dd(a));
}
CN_FN double __nv_y1(double a)
{
	double sp;
	return cn_bessel_y_special(a, &sp) ? sp : cn_dd_value(cn_y1_dd(a));
}

/* yn by forward recurrence Y(k+1) = (2k/x) Y(k) - Y(k-1). */
CN_FN double __nv_yn(int n, double x)
{
	double sp;
	if (n < 0)
		return __builtin_nan("");
	if (cn_bessel_y_special(x, &sp))
		return sp;
	cn_dd a = cn_y0_dd(x), b = cn_y1_dd(x);
	if (n == 0)
		return cn_dd_value(a);
	cn_dd xd = cn_dd_of(x);
	for (int k = 1; k < n; k++) {
		double ratio = 2.0 * k / x;
		/* Y(n, x) is negative and grows with n for small x: past the range it is -inf */
		if (cn_isinf(ratio) || cn_isinf(b.hi) || __builtin_fabs(b.hi) * ratio > CN_BESSEL_BIG)
			return -__builtin_inf();
		cn_dd c = cn_dd_sub(cn_dd_mul(cn_dd_div(cn_dd_of(2.0 * k), xd), b), a);
		a = b;
		b = c;
	}
	return cn_dd_value(b);
}

/* jn above x = n: the forward recurrence from J0 and J1. */
CN_INL double cn_jn_forward(int n, double x)
{
	cn_dd p = cn_j0_dd(x), cur = cn_j1_dd(x), xd = cn_dd_of(x);
	for (int k = 1; k < n; k++) {
		cn_dd nx = cn_dd_sub(cn_dd_mul(cn_dd_div(cn_dd_of(2.0 * k), xd), cur), p);
		p = cur;
		cur = nx;
	}
	return cn_dd_value(cur);
}

/* jn below x = n: Miller's backward recurrence, normalised by the sum of the even terms. */
CN_INL double cn_jn_miller(int n, double x)
{
	long long m = (long long)n + CN_MILLER_PAD + (long long)__builtin_sqrt(60.0 * n) + (long long)x;
	m += m & 1;				/* start at an even index */
	double next = 0.0, cur = 1.0e-30, sum = 0.0, jn = 0.0;
	for (long long k = m; k >= 1; k--) {	/* cur is J(k), next is J(k + 1) */
		double prev = 2.0 * k / x * cur - next;
		next = cur;
		cur = prev;			/* now J(k - 1) */
		if (k - 1 == n)
			jn = cur;
		if (((k - 1) & 1) == 0 && k - 1 > 0)
			sum += 2.0 * cur;
		if (__builtin_fabs(cur) > CN_MILLER_RESCALE) {
			cur *= CN_MILLER_RESCALE_BY;
			next *= CN_MILLER_RESCALE_BY;
			sum *= CN_MILLER_RESCALE_BY;
			jn *= CN_MILLER_RESCALE_BY;
		}
	}
	sum += cur;				/* J(0) */
	return jn / sum;
}

/* jn: forward while x > n, Miller's backward recurrence below. */
CN_FN double __nv_jn(int n, double a)
{
	if (n < 0 || cn_isnan(a))
		return __builtin_nan("");
	double x = __builtin_fabs(a);
	bool negate = cn_signbit(a) && (n & 1);
	if (cn_isinf(x) || (x == 0.0 && n > 0))
		return negate ? -0.0 : 0.0;
	double r;
	/* |J(n, x)| <= (x/2)^n / n!: below 2^-1080 the result is zero.  n! >= (n/e)^n, so the
	 * bound is n (log2(x/2) - log2(n/e)) bits. */
	if (n > 1 && x > 0.0) {
		double bits = (double)n * (__nv_log2(x * 0.5) - __nv_log2((double)n * CN_INV_E));
		if (bits < -CN_JN_UNDERFLOW_BITS)
			return negate ? -0.0 : 0.0;
	}
	if (n == 0)
		r = cn_dd_value(cn_j0_dd(x));
	else if (n == 1)
		r = cn_dd_value(cn_j1_dd(x));
	else if (x > (double)n)
		r = cn_jn_forward(n, x);
	else
		r = cn_jn_miller(n, x);
	return negate ? -r : r;
}

/* ---- the modified Bessel functions of the first kind ------------------------ */
/* I0 or I1 by the positive series, x <= 40. */
CN_INL cn_dd cn_i_series(int order, cn_dd x)
{
	cn_dd z = cn_dd_scale(cn_dd_mul(x, x), -2);
	cn_dd t = order ? cn_dd_scale(x, -1) : cn_dd_of(1.0), sum = t;
	for (int k = 1; k < CN_BESSEL_MAX_TERMS; k++) {
		t = cn_dd_div(cn_dd_mul(t, z), cn_dd_of((double)k * (k + order)));
		sum = cn_dd_add(sum, t);
		if (t.hi < sum.hi * CN_BESSEL_EPS)
			break;
	}
	return sum;
}

/* I0 or I1 for x > 40: e^x / sqrt(2 pi x) times the alternating series. */
CN_INL double cn_i_asymptotic(int order, double x)
{
	double mu = order ? 4.0 : 0.0;
	cn_dd t = cn_dd_of(1.0), sum = t;
	double last = 1.0;
	for (int k = 1; k < CN_I_ASYMPTOTIC_TERMS; k++) {
		double odd = 2.0 * k - 1.0;
		t = cn_dd_mul_d(t, -(mu - odd * odd) / (8.0 * k * x));
		if (__builtin_fabs(t.hi) > last)
			break;
		last = __builtin_fabs(t.hi);
		sum = cn_dd_add(sum, t);
		if (last < CN_I_ASYMPTOTIC_EPS)
			break;
	}
	cn_dd arg = cn_dd_sub(cn_dd_sub(cn_dd_of(x), CN_DD_HALF_LN_2PI), cn_dd_scale(cn_log_dd(cn_dd_of(x)), -1));
	int k;
	cn_dd m = cn_exp_reduced(arg, &k);
	return cn_scalbn(cn_dd_value(cn_dd_mul(m, sum)), k);
}

CN_INL double cn_cyl_bessel_i(int order, double a)
{
	if (cn_isnan(a))
		return a;
	double x = __builtin_fabs(a);
	if (x > CN_BESSEL_I_OVERFLOW)
		return order ? __builtin_copysign(__builtin_inf(), a) : __builtin_inf();
	double r = x <= CN_BESSEL_I_SERIES_LIMIT ? cn_dd_value(cn_i_series(order, cn_dd_of(x))) : cn_i_asymptotic(order, x);
	return order ? __builtin_copysign(r, a) : r;
}

CN_FN double __nv_cyl_bessel_i0(double a) { return cn_cyl_bessel_i(0, a); }
CN_FN double __nv_cyl_bessel_i1(double a) { return cn_cyl_bessel_i(1, a); }
