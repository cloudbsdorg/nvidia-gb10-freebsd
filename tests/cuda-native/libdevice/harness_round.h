/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * harness_round.h - the exact-rounding checker of the libdevice suite (Track
 * #2433, S4b).  An operation with a rounding mode is exact: its result is the
 * correctly rounded value of the true result.  The model gives the true
 * result as an unevaluated sum s + e in quad precision (s the nearest quad,
 * e the exact residual, so the sum is exact even where one quad is not), and
 * round_ext rounds that sum to float or double in the direction asked, by
 * finding the two neighbouring floats of the true value.  A result must equal
 * the expected one bit for bit (NaN with NaN).
 */
#ifndef LIBDEVICE_HARNESS_ROUND_H_
#define LIBDEVICE_HARNESS_ROUND_H_

#include "harness.h"

namespace ld {

/* The products below are exact only with a 113-bit long double (IEEE quad):
 * the suite refuses to build where that is not so. */
#ifndef __CUDA_ARCH__
static_assert(std::numeric_limits<long double>::digits >= 113, "long double must be IEEE quad");
#endif

enum Dir { DIR_RN, DIR_RZ, DIR_RD, DIR_RU };

struct Ext {
	long double s, e;
};

template <class T> bool same_value(T a, T b);
template <class T> bool same_value_t(T a, T b) { return same_value<T>(a, b); }
template <class T> bool same_value(T a, T b)
{
	if (a != a)
		return b != b;
	return std::memcmp(&a, &b, sizeof(T)) == 0;
}

/* The neighbours of c toward plus and minus infinity. */
template <class T> T next_up(T c) { return std::nextafter(c, Traits<T>::inf()); }
template <class T> T next_down(T c) { return std::nextafter(c, -Traits<T>::inf()); }

/* The value an infinity stands for in a distance: the next power of two. */
template <class T> long double as_distance(T v, int sign)
{
	if (!is_inf(v))
		return (long double)v;
	return sign * ldexpl(1.0L, std::is_same<T, float>::value ? 128 : 1024);
}

template <class T> bool mantissa_even(T v)
{
	if (is_inf(v))
		return true;	/* the virtual 2^emax has a zero fraction */
	uint64_t b = 0;
	std::memcpy(&b, &v, sizeof(T));
	return (b & 1) == 0;
}

template <class T> T round_ext(Ext x, Dir d)
{
	long double s = x.s, e = x.e;
	if (s != s)
		return Traits<T>::nan();
	if (is_inf(s))
		return (T)s;
	if (s == 0 && e == 0)
		return (T)s;
	T nearest = (T)s;
	T lo, hi;
	if (is_inf(nearest)) {			/* s is beyond the finite range */
		if (nearest > 0) {
			lo = Traits<T>::maxv();
			hi = nearest;
		} else {
			hi = -Traits<T>::maxv();
			lo = nearest;
		}
	} else if ((long double)nearest == s) {
		if (e == 0)
			return nearest;
		if (e > 0) {
			lo = nearest;
			hi = next_up(nearest);
		} else {
			hi = nearest;
			lo = next_down(nearest);
		}
	} else if ((long double)nearest < s) {
		lo = nearest;
		hi = next_up(nearest);
	} else {
		hi = nearest;
		lo = next_down(nearest);
	}
	long double v_sign = (s != 0 ? s : e);
	switch (d) {
	case DIR_RD: return lo;
	case DIR_RU: return hi;
	case DIR_RZ: return v_sign > 0 ? lo : hi;
	case DIR_RN: break;
	}
	long double dl = (s - as_distance(lo, -1)) + e;
	long double dh = (as_distance(hi, 1) - s) - e;
	if (dl < dh)
		return lo;
	if (dl > dh)
		return hi;
	return mantissa_even(lo) ? lo : hi;
}

/* ---- the models ----------------------------------------------------------- */
inline Ext ext_add(long double a, long double b, Dir d)
{
	long double s = a + b;
	if (!is_finite(s))
		return {s, 0};
	long double bb = s - a;
	long double e = (a - (s - bb)) + (b - bb);
	if (s == 0 && e == 0) {		/* an exact zero: its sign depends on the mode */
		bool same_zeros = a == 0 && b == 0 && std::signbit(a) == std::signbit(b);
		s = (same_zeros ? std::signbit(a) : d == DIR_RD) ? -0.0L : 0.0L;
	}
	return {s, e};
}
inline Ext ext_mul(long double a, long double b)
{
	long double p = a * b;
	if (!is_finite(p))
		return {p, 0};
	return {p, fmal(a, b, -p)};
}
inline Ext ext_div(long double a, long double b)
{
	long double s = a / b;
	if (!is_finite(s) || s == 0)
		return {s, 0};
	return {s, fmal(-s, b, a) / b};
}
inline Ext ext_rcp(long double a) { return ext_div(1.0L, a); }
inline Ext ext_sqrt(long double a)
{
	long double s = sqrtl(a);
	if (!is_finite(s) || s == 0)
		return {s, 0};
	return {s, fmal(-s, s, a) / (2 * s)};
}
inline Ext ext_fma(long double a, long double b, long double c, Dir d)
{
	Ext p = ext_mul(a, b);		/* a*b = p.s + p.e exactly */
	Ext sum = ext_add(p.s, c, d);	/* p.s + c = sum.s + sum.e exactly */
	if (!is_finite(sum.s))
		return sum;
	return {sum.s, sum.e + p.e};
}

/* ---- the checkers ---------------------------------------------------------- */
/* T is the result type, A the argument type (a conversion has two). */
template <class T, class A = T, class F, class M>
void rounded1(const char *name, F f, M model, Dir d, Range r)
{
	Rng rng(0x510e527fade682d1ULL ^ name_seed(name));
	int bad = 0;
	each_arg<A>(r, rng, [&](A x) { bad += !same_value(f(x), round_ext<T>(model((long double)x), d)); });
	row_exact(name, bad);
}

template <class T, class F, class M>
void rounded2(const char *name, F f, M model, Dir d, Range r)
{
	Rng rng(0x9b05688c2b3e6c1fULL ^ name_seed(name));
	int bad = 0;
	each_pair<T>(r, r, rng, [&](T x, T y) {
		bad += !same_value(f(x, y), round_ext<T>(model((long double)x, (long double)y), d));
	});
	row_exact(name, bad);
}

template <class T, class F, class M>
void rounded3(const char *name, F f, M model, Dir d, Range r)
{
	Rng rng(0x1f83d9abfb41bd6bULL ^ name_seed(name));
	int bad = 0;
	each_arg<T>(r, rng, [&](T x) {
		Rng o(rng.next());
		for (int k = 0; k < PROBES_PER_CASE * 4; k++) {
			T y = (T)(r.lo + (r.hi - r.lo) * o.unit()), z = (T)(r.lo + (r.hi - r.lo) * o.unit());
			if (k & 1)
				z = (T)(-(long double)x * y);	/* cancellation: a*b + c near zero */
			bad += !same_value(f(x, y, z), round_ext<T>(model((long double)x, (long double)y, (long double)z), d));
		}
	});
	row_exact(name, bad);
}

}	/* namespace ld */

#endif /* LIBDEVICE_HARNESS_ROUND_H_ */
