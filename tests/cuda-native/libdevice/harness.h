/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * harness.h - the ULP and equality checkers of the libdevice suite (Track
 * #2433, S4b).  A check evaluates one __nv_ function over a documented set
 * of argument classes (zero, subnormal, normal, inf, nan, large) and
 * compares with a host reference computed in long double (or, for the
 * special functions, in the reference code of refs.h); the error is
 * measured in ULP of the correctly rounded result.  A function whose
 * maximum is above its bound, or whose special-value answer differs, is a
 * FAIL row.  The same row format is written by the device kernel run
 * (tests/cuda-native/libdevice_ulp_device.cu) so a host and a device row
 * of one function read alike.
 */
#ifndef LIBDEVICE_HARNESS_H_
#define LIBDEVICE_HARNESS_H_

#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace ld {

/* Classification without <cmath>'s overload sets, which a CUDA compile of the
 * device program makes ambiguous. */
template <class T> inline bool is_nan(T x) { return x != x; }
template <class T> inline bool is_inf(T x) { return x == x && x - x != 0; }
template <class T> inline bool is_finite(T x) { return x - x == 0; }

/* Argument classes of a case (bit set). */
enum ArgClass {
	CLASS_NORMAL = 1,	/* samples inside [lo, hi] */
	CLASS_ZERO = 2,		/* +0 and -0 */
	CLASS_SUBNORMAL = 4,	/* the smallest and a few subnormals, both signs */
	CLASS_INF = 8,		/* +inf and -inf */
	CLASS_NAN = 16,		/* a quiet NaN */
	CLASS_LARGE = 32,	/* the largest finite values and (trig) huge arguments */
	CLASS_ALL = 63
};

/* Samples per case in the normal class: a log-uniform and a uniform half. */
enum { SAMPLES_PER_CASE = 3000, PROBES_PER_CASE = 4 };

struct Range {
	long double lo, hi;
	unsigned classes;
};

struct Stats {
	int total, failed;
};
static Stats g_stats;

/* FNV-1a of the row name: every row has its own stream of arguments, and the
 * same one on every run. */
inline uint64_t name_seed(const char *name)
{
	uint64_t h = 0xcbf29ce484222325ULL;
	for (; *name; name++)
		h = (h ^ (unsigned char)*name) * 0x100000001b3ULL;
	return h;
}

/* xorshift64*: the suite is deterministic. */
struct Rng {
	uint64_t s;
	explicit Rng(uint64_t seed) : s(seed ? seed : 1) {}
	uint64_t next()
	{
		s ^= s >> 12;
		s ^= s << 25;
		s ^= s >> 27;
		return s * 2685821657736338717ULL;
	}
	/* uniform in [0, 1) */
	long double unit() { return (long double)(next() >> 11) / 9007199254740992.0L; }
};

template <class T> struct Traits;
template <> struct Traits<float> {
	enum { MANT = 24, MIN_EXP = -126 };
	static float nan() { return __builtin_nanf(""); }
	static float inf() { return __builtin_inff(); }
	static float tiny() { return FLT_TRUE_MIN; }
	static float maxv() { return FLT_MAX; }
};
template <> struct Traits<double> {
	enum { MANT = 53, MIN_EXP = -1022 };
	static double nan() { return __builtin_nan(""); }
	static double inf() { return __builtin_inf(); }
	static double tiny() { return DBL_TRUE_MIN; }
	static double maxv() { return DBL_MAX; }
};

/* The distance, in units of the last place of the correctly rounded result,
 * between got and ref.  A NaN must meet a NaN, an infinity the same
 * infinity; a reference that rounds beyond the finite range expects inf. */
template <class T> double ulp_error(T got, long double ref)
{
	typedef Traits<T> Tr;
	if (is_nan(ref))
		return is_nan(got) ? 0.0 : INFINITY;
	if (is_nan(got))
		return INFINITY;
	long double lim = (long double)Tr::maxv();
	long double over = lim * (1.0L + ldexpl(1.0L, -Tr::MANT));
	if (fabsl(ref) >= over)
		return (is_inf(got) && (got < 0) == (ref < 0)) ? 0.0 : INFINITY;
	if (is_inf(got))
		return (fabsl(ref) > lim) ? 0.0 : INFINITY;
	if (ref == 0.0L)
		return got == 0 ? 0.0 : INFINITY;
	int e;
	frexpl(ref, &e);	/* |ref| in [2^(e-1), 2^e) */
	int ue = e - 1 - (Tr::MANT - 1);
	if (ue < Tr::MIN_EXP - (Tr::MANT - 1))
		ue = Tr::MIN_EXP - (Tr::MANT - 1);
	long double d = fabsl((long double)got - ref);
	return (double)ldexpl(d, -ue);
}

inline void row(const char *name, double max, double bound, bool ok)
{
	g_stats.total++;
	if (!ok)
		g_stats.failed++;
	std::printf("%s %-24s max_ulp=%-9.4f bound=%g\n", ok ? "ok  " : "FAIL", name, max, bound);
}

/* The arguments that gave the worst error, printed under a failed row. */
struct Worst {
	double err = 0;
	long double x = 0, y = 0, z = 0, t = 0;
	void note(double e, long double ax, long double ay = 0, long double az = 0, long double at = 0)
	{
		if (e > err || e != e) {
			err = e;
			x = ax;
			y = ay;
			z = az;
			t = at;
		}
	}
};
inline void row_worst(const char *name, const Worst &w, double bound)
{
	bool ok = w.err <= bound;
	row(name, w.err, bound, ok);
	if (!ok)
		std::printf("     worst at x=%.21Lg y=%.21Lg z=%.21Lg t=%.21Lg\n", w.x, w.y, w.z, w.t);
}

/* A row whose bound depends on the argument: the column is the largest
 * error / bound over the arguments, and the row passes at or below 1. */
inline void row_ratio(const char *name, double max_ratio, bool ok)
{
	g_stats.total++;
	if (!ok)
		g_stats.failed++;
	std::printf("%s %-24s max_ratio=%-7.4f bound=1 (error / bound)\n", ok ? "ok  " : "FAIL", name, max_ratio);
}

/* A row of an operation that must be exact: the count of wrong results. */
inline void row_exact(const char *name, int wrong)
{
	g_stats.total++;
	if (wrong)
		g_stats.failed++;
	std::printf("%s %-24s wrong=%d\n", wrong ? "FAIL" : "ok  ", name, wrong);
}

template <class T> T bits_to(uint64_t v);
template <> inline float bits_to<float>(uint64_t v) { uint32_t u = (uint32_t)v; float f; std::memcpy(&f, &u, 4); return f; }
template <> inline double bits_to<double>(uint64_t v) { double f; std::memcpy(&f, &v, 8); return f; }

/* Calls fn(x) for the arguments of the classes in r. */
template <class T, class Fn> void each_arg(const Range &r, Rng &rng, Fn fn)
{
	typedef Traits<T> Tr;
	if (r.classes & CLASS_ZERO) { fn((T)0); fn(-(T)0); }
	if (r.classes & CLASS_SUBNORMAL) {
		fn(Tr::tiny()); fn(-Tr::tiny());
		fn(Tr::tiny() * 12345); fn(-Tr::tiny() * 777);
		fn((T)(std::is_same<T, float>::value ? FLT_MIN / 3 : DBL_MIN / 3));
	}
	if (r.classes & CLASS_INF) { fn(Tr::inf()); fn(-Tr::inf()); }
	if (r.classes & CLASS_NAN) fn(Tr::nan());
	if (r.classes & CLASS_LARGE) {
		fn(Tr::maxv()); fn(-Tr::maxv());
		for (int i = 0; i < 40; i++) {
			long double m = 1.0L + rng.unit();
			int ex = std::is_same<T, float>::value ? 30 + (int)(rng.next() % 97) : 60 + (int)(rng.next() % 960);
			T v = (T)ldexpl(m, ex);
			fn(rng.next() & 1 ? v : -v);
		}
	}
	if (r.classes & CLASS_NORMAL) {
		/* the end points and the points the functions are known to turn at */
		fn((T)r.lo); fn((T)r.hi);
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			long double u = rng.unit(), x;
			if (i & 1) {
				x = r.lo + (r.hi - r.lo) * u;
			} else if (r.lo > 0) {	/* log-uniform over a positive range */
				x = r.lo * powl(r.hi / r.lo, u);
			} else {	/* magnitudes spread over the decades toward zero */
				long double mag = fmaxl(fabsl(r.lo), fabsl(r.hi));
				x = (rng.next() & 1 ? mag : -mag) * powl(2.0L, -40.0L * u);
				if (x < r.lo || x > r.hi)
					x = r.lo + (r.hi - r.lo) * u;
			}
			fn((T)x);
		}
	}
}

/* ---- one argument -------------------------------------------------------- */
template <class T, class F, class R>
void run1(const char *name, F f, R ref, Range r, double bound)
{
	Rng rng(0x9e3779b97f4a7c15ULL ^ name_seed(name));
	Worst w;
	each_arg<T>(r, rng, [&](T x) { w.note(ulp_error<T>(f(x), ref((long double)x)), (long double)x); });
	row_worst(name, w, bound);
}

/* ---- two arguments: x over rx, y over ry ---------------------------------- */
/* Calls fn(x, y) for the edge and special values of x with sampled y, then
 * the edge and special values of y with sampled x, then sampled pairs. */
template <class T, class Fn> void each_pair(const Range &rx, const Range &ry, Rng &rng, Fn fn)
{
	for (int side = 0; side < 2; side++) {
		const Range &edge = side ? ry : rx;
		const Range &body = side ? rx : ry;
		Range e = edge;
		if (side)
			e.classes &= ~(unsigned)CLASS_NORMAL;
		each_arg<T>(e, rng, [&](T v) {
			Rng other(rng.next());
			for (int k = 0; k < PROBES_PER_CASE; k++) {
				T w = (T)(body.lo + (body.hi - body.lo) * other.unit());
				if (side)
					fn(w, v);
				else
					fn(v, w);
			}
		});
	}
}

template <class T, class F, class R>
void run2(const char *name, F f, R ref, Range rx, Range ry, double bound)
{
	Rng rng(0x2545f4914f6cdd1dULL ^ name_seed(name));
	Worst w;
	each_pair<T>(rx, ry, rng, [&](T x, T y) {
		w.note(ulp_error<T>(f(x, y), ref((long double)x, (long double)y)), (long double)x, (long double)y);
	});
	row_worst(name, w, bound);
}

/* ---- three arguments ----------------------------------------------------- */
template <class T, class F, class R>
void run3(const char *name, F f, R ref, Range rx, double bound)
{
	Rng rng(0xda942042e4dd58b5ULL ^ name_seed(name));
	Worst w;
	each_arg<T>(rx, rng, [&](T x) {
		Rng r2(rng.next());
		for (int k = 0; k < PROBES_PER_CASE * 4; k++) {
			T y = (T)(rx.lo + (rx.hi - rx.lo) * r2.unit());
			T z = (T)(rx.lo + (rx.hi - rx.lo) * r2.unit());
			w.note(ulp_error<T>(f(x, y, z), ref((long double)x, (long double)y, (long double)z)),
			    (long double)x, (long double)y, (long double)z);
		}
	});
	row_worst(name, w, bound);
}

/* ---- exact results over 32-bit and 64-bit integers ----------------------- */
/* The edge operands, cut to the width of the argument type. */
static const uint64_t EDGE_BITS[] = {
	0, 1, ~0ULL, 0x7fffffffffffffffULL, 0x8000000000000000ULL, 0x55, 0x8000,
	0x00ff00ff, 0x7f807f80, 0x80008000ULL
};
enum { EDGE_COUNT = sizeof(EDGE_BITS) / sizeof(EDGE_BITS[0]) };

template <class A, class F, class M>
void exact1(const char *name, F f, M model)
{
	Rng rng(0x6a09e667f3bcc909ULL ^ name_seed(name));
	int bad = 0;
	for (int i = 0; i < EDGE_COUNT + SAMPLES_PER_CASE; i++) {
		A v = (A)(i < EDGE_COUNT ? EDGE_BITS[i] : rng.next());
		bad += !(f(v) == model(v));
	}
	row_exact(name, bad);
}

template <class A, class F, class M>
void exact2(const char *name, F f, M model)
{
	Rng rng(0xbb67ae8584caa73bULL ^ name_seed(name));
	int bad = 0;
	for (int i = 0; i < EDGE_COUNT * EDGE_COUNT + SAMPLES_PER_CASE; i++) {
		A a, b;
		if (i < EDGE_COUNT * EDGE_COUNT) {
			a = (A)EDGE_BITS[i / EDGE_COUNT];
			b = (A)EDGE_BITS[i % EDGE_COUNT];
		} else {
			a = (A)rng.next();
			b = (A)rng.next();
			/* lane-equal operands are likely, since the comparisons turn there */
			if (i % 5 == 0)
				b = (A)(a ^ ((A)rng.next() & (A)0x0000ff00));
		}
		bad += !(f(a, b) == model(a, b));
	}
	row_exact(name, bad);
}

template <class A, class F, class M>
void exact3(const char *name, F f, M model)
{
	Rng rng(0x3c6ef372fe94f82bULL ^ name_seed(name));
	int bad = 0;
	for (int i = 0; i < SAMPLES_PER_CASE; i++) {
		A a = (A)rng.next(), b = (A)rng.next(), c = (A)rng.next();
		if (i % 3 == 0) c = (A)(rng.next() & 0x76543210u);
		bad += !(f(a, b, c) == model(a, b, c));
	}
	row_exact(name, bad);
}

}	/* namespace ld */

#endif /* LIBDEVICE_HARNESS_H_ */
