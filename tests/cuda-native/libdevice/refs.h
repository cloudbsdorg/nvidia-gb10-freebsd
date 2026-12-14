/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * refs.h - the quad precision references of the special functions, shared by
 * the host suite and the device program (Track #2433, S4b): the power series
 * of the Bessel functions of order 0 and 1 and of the modified ones in quad
 * precision (x up to 40), Miller's recurrence for jn, the forward recurrence
 * for yn, and erfc without the C library's error for tiny arguments.  Beyond
 * x = 40 the C library's j0, j1, y0, y1 stand in (the rows there are
 * absolute-error rows).
 */
#ifndef LIBDEVICE_REFS_H_
#define LIBDEVICE_REFS_H_

#include <cmath>

/* erfc in quad: the library's erfcl returns 1 - x for tiny x, so small
 * arguments go through erfl. */
static long double ref_erfc(long double x)
{
	return fabsl(x) < 0.5L ? 1.0L - erfl(x) : erfcl(x);
}

static const long double kEulerL = 0.57721566490153286060651209008240243104215933593992L;
static const long double kPiQ = 3.14159265358979323846264338327950288L;

/* J0, J1, Y0, Y1 in quad by their series, x in (0, 40]. */
static void bessel_series_quad(long double x, long double *j0, long double *j1, long double *y0, long double *y1)
{
	long double z = x * x / 4, t0 = 1, s0 = 1, h = 0, hs0 = 0;
	long double u = x / 2, s1 = u, hk = 0, hk1 = 1, hs1 = u * hk1;
	for (int k = 1; k < 400; k++) {
		t0 = -t0 * z / ((long double)k * k);
		h += 1.0L / k;
		s0 += t0;
		hs0 += h * t0;
		u = -u * z / ((long double)k * (k + 1));
		hk = hk1;
		hk1 += 1.0L / (k + 1);
		s1 += u;
		hs1 += u * (hk + hk1);
	}
	long double lg = logl(x / 2) + kEulerL;
	*j0 = s0;
	*j1 = s1;
	*y0 = 2 / kPiQ * (lg * s0 - hs0);
	*y1 = 2 / kPiQ * lg * s1 - 2 / (kPiQ * x) - hs1 / kPiQ;
}

static long double ref_j(int order, long double x)
{
	if (x != x)
		return x;
	long double ax = fabsl(x);
	if (std::isinf(ax))
		return 0.0L;
	long double j0, j1, y0, y1;
	if (ax <= 40.0L) {
		if (ax == 0.0L)
			return order == 0 ? 1.0L : x;
		bessel_series_quad(ax, &j0, &j1, &y0, &y1);
		long double r = order == 0 ? j0 : j1;
		return (order == 1 && x < 0) ? -r : r;
	}
	long double r = order == 0 ? (long double)::j0((double)ax) : (long double)::j1((double)ax);
	return (order == 1 && x < 0) ? -r : r;
}

static long double ref_y(int order, long double x)
{
	if (x != x || x < 0.0L)
		return NAN;
	if (x == 0.0L)
		return -INFINITY;
	if (std::isinf(x))
		return 0.0L;
	long double j0, j1, y0, y1;
	if (x <= 40.0L) {
		bessel_series_quad(x, &j0, &j1, &y0, &y1);
		return order == 0 ? y0 : y1;
	}
	return order == 0 ? (long double)::y0((double)x) : (long double)::y1((double)x);
}

/* jn(n, x) in quad by Miller's backward recurrence, n >= 0, x > 0. */
static long double ref_jn(int n, long double x)
{
	if (x != x || n < 0)
		return NAN;
	if (n == 0)
		return ref_j(0, x);
	if (n == 1)
		return ref_j(1, x);
	if (x == 0.0L || std::isinf(x))
		return 0.0L;
	int m = n + 80 + (int)(2 * sqrtl((long double)n)) + (int)x;
	m += m & 1;
	const long double rescale_above = ldexpl(1.0L, 13000), rescale_by = ldexpl(1.0L, -13000);
	long double next = 0, cur = 1.0e-300L, sum = 0, jnv = 0;
	for (int k = m; k >= 1; k--) {
		long double prev = 2.0L * k / x * cur - next;
		next = cur;
		cur = prev;
		if (k - 1 == n)
			jnv = cur;
		if (((k - 1) & 1) == 0 && k - 1 > 0)
			sum += 2 * cur;
		if (fabsl(cur) > rescale_above) {
			cur *= rescale_by;
			next *= rescale_by;
			sum *= rescale_by;
			jnv *= rescale_by;
		}
	}
	return jnv / (sum + cur);
}

static long double ref_yn(int n, long double x)
{
	if (x != x || x < 0.0L || n < 0)
		return NAN;
	if (x == 0.0L)
		return -INFINITY;
	if (std::isinf(x))
		return 0.0L;
	long double a = ref_y(0, x), b = ref_y(1, x);
	if (n == 0)
		return a;
	for (int k = 1; k < n; k++) {
		long double c = 2.0L * k / x * b - a;
		a = b;
		b = c;
	}
	return b;
}

static long double ref_i(int order, long double x)
{
	if (x != x)
		return x;
	long double ax = fabsl(x);
	if (std::isinf(ax))
		return order ? x : INFINITY;
	long double z = ax * ax / 4, t = order ? ax / 2 : 1.0L, s = t;
	for (int k = 1; k < 4000; k++) {
		t = t * z / ((long double)k * (k + order));
		s += t;
		if (t < s * 1.0e-36L)
			break;
	}
	return (order && x < 0) ? -s : s;
}


static const long double kSqrtPiL = 1.77245385090551602729816748334114518L;
static const long double kSqrt2L = 1.41421356237309504880168872420969808L;

/* erfcx(x) in quad: the product for small x, the continued fraction beyond. */
static long double ref_erfcx(long double x)
{
	if (x != x)
		return x;
	if (x < 5.0L)
		return expl(x * x) * ref_erfc(x);
	if (std::isinf(x))
		return 0.0L;
	long double t = 1.0L, inv = 1.0L / (2 * x * x);
	for (int k = 600; k >= 1; k--)
		t = 1.0L + (k * inv) / t;
	return 1.0L / (x * kSqrtPiL * t);
}

/* erfc(z) = q for z >= ... : Newton on ln erfc, in quad. */
static long double ref_erfcinv_pos(long double q, long double start)
{
	long double z = start;
	for (int i = 0; i < 12; i++) {
		long double ex = ref_erfcx(z);
		long double g = logl(ex) - z * z - logl(q);
		z += g * (kSqrtPiL / 2) * ex;
	}
	return z;
}

static long double ref_erfinv(long double y, long double start)
{
	long double ay = fabsl(y);
	if (y != y || ay > 1.0L)
		return NAN;
	if (ay == 1.0L)
		return y > 0 ? INFINITY : -INFINITY;
	if (ay == 0.0L)
		return y;
	long double z;
	if (ay > 0.5L) {
		z = ref_erfcinv_pos(1.0L - ay, fabsl(start) > 0.4L && std::isfinite((double)start) ? fabsl(start) : 1.0L);
	} else {
		z = fabsl(start);
		for (int i = 0; i < 12; i++)
			z -= (erfl(z) - ay) / (2 / kSqrtPiL * expl(-z * z));
	}
	return y < 0 ? -z : z;
}

static long double ref_erfcinv(long double q, long double start)
{
	if (q != q || q < 0.0L || q > 2.0L)
		return NAN;
	if (q == 0.0L)
		return INFINITY;
	if (q == 2.0L)
		return -INFINITY;
	if (q == 1.0L)
		return 0.0L;
	if (q < 1.0L)
		return ref_erfcinv_pos(q, fabsl(start) > 0.4L ? fabsl(start) : 0.5L);
	return ref_erfinv(1.0L - q, start);	/* erfcinv(q) = erfinv(1 - q) */
}

/* normcdfinv(p) = -sqrt(2) erfcinv(2 p): the one dispatch lives in ref_erfcinv. */
static long double ref_normcdfinv(long double p, long double start)
{
	if (p != p || p < 0.0L || p > 1.0L)
		return NAN;
	if (p == 0.0L)
		return -INFINITY;
	if (p == 1.0L)
		return INFINITY;
	return -kSqrt2L * ref_erfcinv(2 * p, -start / kSqrt2L);
}

#endif /* LIBDEVICE_REFS_H_ */
