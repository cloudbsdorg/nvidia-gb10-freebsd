/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/roots.inc - sqrt, rsqrt, cbrt, rcbrt, hypot, rhypot, the 3- and
 * 4-dimensional norms and their reciprocals, and the n-dimensional norm, in
 * double (Track #2433, S4b).  Documented bounds (CUDA Math API): sqrt 0 (it is
 * the sqrt.rn instruction), cbrt 1, rcbrt 1, rsqrt 1, hypot 2, rhypot 1,
 * norm3d 2, norm4d 2, rnorm3d 1, rnorm4d 1; norm and rnorm have no bound
 * (the API calls them fast algorithms that lose accuracy to round-off) and
 * are accurate here.  The sums of squares are formed in double-double after
 * scaling by a power of two so nothing overflows or underflows, and the root
 * is one double-double square root.
 */

CN_FN double __nv_sqrt(double a) { return __nvvm_sqrt_rn_d(a); }

CN_FN double __nv_rsqrt(double a)
{
	if (cn_isnan(a) || a < 0.0)
		return __builtin_nan("");
	if (a == 0.0)
		return __builtin_copysign(__builtin_inf(), a);
	if (cn_isinf(a))
		return 0.0;
	int e = cn_ilogb_finite(a);
	int h = e >> 1;				/* a = m 2^(2h) with m in [1, 4) */
	cn_dd m = cn_dd_of(cn_scalbn(a, -2 * h));
	cn_dd r = cn_dd_div(cn_dd_of(1.0), cn_dd_sqrt(m));
	return cn_scalbn(cn_dd_value(r), -h);
}

/* Reciprocal, as the high half of the 1/x seed: the result of rcp64h is the
 * upper 32 bits of 1/x as a double (PTX rcp.approx.ftz.f64's contract). */
CN_FN double __nv_rcp64h(double a)
{
	double r = __nvvm_rcp_rn_d(a);
	return cn_from_bits(cn_bits(r) & ~CN_LO32);
}

/* cbrt of a finite nonzero positive x: a seed from exp and log, then one
 * Newton step in double-double.  Returns the root as a double-double and the
 * binary exponent separately (x = m 2^(3k), root = cbrt(m) 2^k). */
CN_INL cn_dd cn_cbrt_dd(double x, int *k)
{
	int e = cn_ilogb_finite(x);
	int q = e >= 0 ? e / 3 : -((2 - e) / 3);	/* floor(e / 3) */
	*k = q;
	double m = cn_scalbn(x, -3 * q);		/* [1, 8) */
	double y0 = __nv_exp(__nv_log(m) * (1.0 / 3.0));
	cn_dd y = cn_dd_of(y0);
	cn_dd y2 = cn_dd_mul(y, y);
	cn_dd resid = cn_dd_add_d(cn_dd_mul(y2, y), -m);	/* y^3 - m */
	cn_dd corr = cn_dd_div(resid, cn_dd_mul_d(y2, 3.0));
	return cn_dd_sub(y, corr);
}

CN_FN double __nv_cbrt(double a)
{
	if (cn_isnan(a) || cn_isinf(a) || a == 0.0)
		return a;
	int k;
	cn_dd r = cn_cbrt_dd(__builtin_fabs(a), &k);
	return __builtin_copysign(cn_scalbn(cn_dd_value(r), k), a);
}

CN_FN double __nv_rcbrt(double a)
{
	if (cn_isnan(a))
		return a;
	if (a == 0.0)
		return __builtin_copysign(__builtin_inf(), a);
	if (cn_isinf(a))
		return __builtin_copysign(0.0, a);
	int k;
	cn_dd r = cn_cbrt_dd(__builtin_fabs(a), &k);
	return __builtin_copysign(cn_scalbn(cn_dd_value(cn_dd_div(cn_dd_of(1.0), r)), -k), a);
}

/* ---- norms ----------------------------------------------------------------- */
/* The classification of a vector of doubles for the norm functions. */
enum cn_norm_kind { CN_NORM_FINITE, CN_NORM_INF, CN_NORM_NAN };

/* The sum of squares of v[0..n) (float or double elements), scaled: sum = (sum of (v[i] 2^-s)^2), with s
 * the exponent of the largest magnitude. */
template <class T> CN_INL cn_norm_kind cn_norm_sum(const T *v, int n, cn_dd *sum, int *scale)
{
	double mx = 0.0;
	bool nan = false;
	for (int i = 0; i < n; i++) {
		double ax = __builtin_fabs((double)v[i]);
		if (cn_isinf(ax))
			return CN_NORM_INF;
		if (cn_isnan(ax))
			nan = true;
		else if (ax > mx)
			mx = ax;
	}
	if (nan)
		return CN_NORM_NAN;
	*scale = mx == 0.0 ? 0 : cn_ilogb_finite(mx);
	cn_dd acc = cn_dd_of(0.0);
	for (int i = 0; i < n; i++) {
		double u = cn_scalbn((double)v[i], -*scale);
		acc = cn_dd_add(acc, cn_two_prod(u, u));
	}
	*sum = acc;
	return CN_NORM_FINITE;
}

/* norm of v[0..n): +inf if any element is infinite, NaN if any is NaN. */
template <class T> CN_INL double cn_norm(const T *v, int n)
{
	cn_dd sum;
	int s;
	cn_norm_kind kind = cn_norm_sum(v, n, &sum, &s);
	if (kind == CN_NORM_INF)
		return __builtin_inf();
	if (kind == CN_NORM_NAN)
		return __builtin_nan("");
	if (sum.hi == 0.0)
		return 0.0;
	return cn_scalbn(cn_dd_value(cn_dd_sqrt(sum)), s);
}
template <class T> CN_INL double cn_rnorm(const T *v, int n)
{
	cn_dd sum;
	int s;
	cn_norm_kind kind = cn_norm_sum(v, n, &sum, &s);
	if (kind == CN_NORM_INF)
		return 0.0;
	if (kind == CN_NORM_NAN)
		return __builtin_nan("");
	if (sum.hi == 0.0)
		return __builtin_inf();
	return cn_scalbn(cn_dd_value(cn_dd_div(cn_dd_of(1.0), cn_dd_sqrt(sum))), -s);
}

CN_FN double __nv_hypot(double a, double b) { double v[2] = {a, b}; return cn_norm(v, 2); }
CN_FN double __nv_rhypot(double a, double b) { double v[2] = {a, b}; return cn_rnorm(v, 2); }
CN_FN double __nv_norm3d(double a, double b, double c) { double v[3] = {a, b, c}; return cn_norm(v, 3); }
CN_FN double __nv_rnorm3d(double a, double b, double c) { double v[3] = {a, b, c}; return cn_rnorm(v, 3); }
CN_FN double __nv_norm4d(double a, double b, double c, double d) { double v[4] = {a, b, c, d}; return cn_norm(v, 4); }
CN_FN double __nv_rnorm4d(double a, double b, double c, double d) { double v[4] = {a, b, c, d}; return cn_rnorm(v, 4); }
/* A dimension below 1 is an empty vector: norm 0, reciprocal norm +inf. */
CN_FN double __nv_norm(int n, const double *p) { return n < 1 ? 0.0 : cn_norm(p, n); }
CN_FN double __nv_rnorm(int n, const double *p) { return n < 1 ? __builtin_inf() : cn_rnorm(p, n); }
