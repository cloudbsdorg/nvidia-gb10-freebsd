/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp64/dd.inc - double-double arithmetic and the exponent helpers the double
 * precision parts of libdevice are built on (Track #2433, S4b).  A cn_dd is
 * an unevaluated sum hi + lo of two doubles with |lo| <= ulp(hi) / 2, about
 * 104 bits of precision.  The error-free transformations (two_sum, two_prod
 * by fma) and the add, multiply, divide and square root below are the
 * standard algorithms of the double-double literature (Dekker 1971, Knuth
 * 1969, Joldes, Muller and Popescu 2017): each is a short sequence of IEEE
 * operations whose error is bounded by a small multiple of 2^-106 of the
 * result.  Every function of the library that needs more than a double
 * computes in this type and rounds once at the end, which is how the
 * documented bounds (one or two ulp) are met with margin.
 *
 * The file is compiled with contraction off (libdevice.cu): an a*b + c must
 * stay two roundings where the algorithm says so.
 */

struct cn_dd {
	double hi, lo;
};

/* IEEE binary64: 1 sign, 11 exponent (bias 1023), 52 fraction bits. */
enum {
	CN_D_FRAC_BITS = 52, CN_D_BIAS = 1023, CN_D_EXP_MASK = 0x7ff,
	CN_D_MAX_EXP = 1023, CN_D_MIN_EXP = -1022, CN_D_SIGN_SHIFT = 63
};
static const cn_u64 CN_D_FRAC_MASK = (1ULL << CN_D_FRAC_BITS) - 1;
static const cn_u64 CN_D_SIGN_BIT = 1ULL << CN_D_SIGN_SHIFT;
static const cn_u64 CN_LO32 = 0xffffffffULL;
static const double CN_TWO_POW_52 = 4503599627370496.0;
static const double CN_TWO_POW_53 = 9007199254740992.0;

CN_INL cn_u64 cn_bits(double x) { cn_u64 b; __builtin_memcpy(&b, &x, sizeof b); return b; }
CN_INL double cn_from_bits(cn_u64 b) { double x; __builtin_memcpy(&x, &b, sizeof x); return x; }
/* The biased exponent field of x. */
CN_INL int cn_exp_field(double x) { return (int)((cn_bits(x) >> CN_D_FRAC_BITS) & CN_D_EXP_MASK); }
CN_INL bool cn_isnan(double x) { return x != x; }
CN_INL bool cn_isinf(double x) { return __builtin_fabs(x) == __builtin_inf(); }
CN_INL bool cn_signbit(double x) { return (cn_bits(x) & CN_D_SIGN_BIT) != 0; }

/* 2^n for n in [-1022, 1023]. */
CN_INL double cn_pow2i(int n) { return cn_from_bits((cn_u64)(n + CN_D_BIAS) << CN_D_FRAC_BITS); }

/* x * 2^n with a single rounding, for any n (the two-step form keeps every
 * intermediate normal when the final result is). */
enum { CN_SCALE_LIMIT = 2200, CN_SCALE_DOWN_STEP = 969 };
CN_INL double cn_scalbn(double x, int n)
{
	if (n > CN_SCALE_LIMIT)
		n = CN_SCALE_LIMIT;
	if (n < -CN_SCALE_LIMIT)
		n = -CN_SCALE_LIMIT;
	while (n > CN_D_MAX_EXP) {
		x *= cn_pow2i(CN_D_MAX_EXP);
		n -= CN_D_MAX_EXP;
	}
	while (n < CN_D_MIN_EXP) {
		x *= cn_pow2i(-CN_SCALE_DOWN_STEP);
		n += CN_SCALE_DOWN_STEP;
	}
	return x * cn_pow2i(n);
}

/* The unbiased exponent of a nonzero finite x (subnormals normalised). */
CN_INL int cn_ilogb_finite(double x)
{
	int e = cn_exp_field(x);
	if (e != 0)
		return e - CN_D_BIAS;
	/* a subnormal: the position of its leading fraction bit */
	cn_u64 frac = cn_bits(x) & CN_D_FRAC_MASK;
	return CN_D_MIN_EXP - CN_D_FRAC_BITS + (63 - __builtin_clzll(frac));
}

CN_INL cn_dd cn_dd_make(double hi, double lo) { cn_dd r = {hi, lo}; return r; }
CN_INL cn_dd cn_dd_of(double x) { return cn_dd_make(x, 0.0); }
CN_INL cn_dd cn_two_sum(double a, double b)
{
	double s = a + b, bb = s - a;
	return cn_dd_make(s, (a - (s - bb)) + (b - bb));
}
/* Requires |a| >= |b| or a == 0. */
CN_INL cn_dd cn_fast_two_sum(double a, double b)
{
	double s = a + b;
	return cn_dd_make(s, b - (s - a));
}
CN_INL cn_dd cn_two_prod(double a, double b)
{
	double p = a * b;
	return cn_dd_make(p, __builtin_fma(a, b, -p));
}
CN_INL cn_dd cn_dd_neg(cn_dd x) { return cn_dd_make(-x.hi, -x.lo); }
CN_INL cn_dd cn_dd_add(cn_dd x, cn_dd y)
{
	cn_dd s = cn_two_sum(x.hi, y.hi), t = cn_two_sum(x.lo, y.lo);
	s.lo += t.hi;
	s = cn_fast_two_sum(s.hi, s.lo);
	s.lo += t.lo;
	return cn_fast_two_sum(s.hi, s.lo);
}
CN_INL cn_dd cn_dd_add_d(cn_dd x, double b)
{
	cn_dd s = cn_two_sum(x.hi, b);
	s.lo += x.lo;
	return cn_fast_two_sum(s.hi, s.lo);
}
CN_INL cn_dd cn_dd_sub(cn_dd x, cn_dd y) { return cn_dd_add(x, cn_dd_neg(y)); }
CN_INL cn_dd cn_dd_mul(cn_dd x, cn_dd y)
{
	cn_dd p = cn_two_prod(x.hi, y.hi);
	p.lo += x.hi * y.lo + x.lo * y.hi;
	return cn_fast_two_sum(p.hi, p.lo);
}
CN_INL cn_dd cn_dd_mul_d(cn_dd x, double b)
{
	cn_dd p = cn_two_prod(x.hi, b);
	p.lo += x.lo * b;
	return cn_fast_two_sum(p.hi, p.lo);
}
CN_INL cn_dd cn_dd_div(cn_dd x, cn_dd y)
{
	double q1 = x.hi / y.hi;
	cn_dd r = cn_dd_sub(x, cn_dd_mul_d(y, q1));
	double q2 = r.hi / y.hi;
	r = cn_dd_sub(r, cn_dd_mul_d(y, q2));
	double q3 = r.hi / y.hi;
	return cn_dd_add_d(cn_fast_two_sum(q1, q2), q3);
}
/* sqrt for x.hi > 0: one Newton correction of the double root. */
CN_INL cn_dd cn_dd_sqrt(cn_dd x)
{
	if (x.hi <= 0.0)
		return cn_dd_of(x.hi == 0.0 ? 0.0 : __builtin_nan(""));
	double s = __builtin_sqrt(x.hi);
	cn_dd t = cn_dd_sub(x, cn_two_prod(s, s));
	return cn_fast_two_sum(s, t.hi / (2.0 * s));
}
/* Multiplication by 2^n, exact while the parts stay normal. */
CN_INL cn_dd cn_dd_scale(cn_dd x, int n) { return cn_dd_make(cn_scalbn(x.hi, n), cn_scalbn(x.lo, n)); }
CN_INL cn_dd cn_dd_abs(cn_dd x) { return x.hi < 0 ? cn_dd_neg(x) : x; }
/* The double nearest the value. */
CN_INL double cn_dd_value(cn_dd x) { return x.hi + x.lo; }

/* Horner evaluation of c[0] + c[1] x + ... + c[n] x^n over double-doubles. */
CN_INL cn_dd cn_dd_horner(const cn_dd *c, int n, cn_dd x)
{
	cn_dd p = c[n];
	for (int i = n - 1; i >= 0; i--)
		p = cn_dd_add(cn_dd_mul(p, x), c[i]);
	return p;
}
