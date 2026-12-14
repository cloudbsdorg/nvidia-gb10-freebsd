/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_convert.inc - the rounding-mode operations, the conversions and the
 * bit reinterpretations of libdevice.  Every result is compared bit for bit
 * with the correctly rounded value of the true result (harness_round.h).
 */

#include "libdevice/harness_round.h"

/* The suite spans many decades of magnitude, both signs, and the specials. */
static const ld::Range kWide = {-1.0e30L, 1.0e30L, ld::CLASS_ALL};

#define LD_DIRS(M, ...) \
	M(rn, ld::DIR_RN, __VA_ARGS__) M(rz, ld::DIR_RZ, __VA_ARGS__) \
	M(rd, ld::DIR_RD, __VA_ARGS__) M(ru, ld::DIR_RU, __VA_ARGS__)
#define LD_DIRS0(M) M(rn, ld::DIR_RN) M(rz, ld::DIR_RZ) M(rd, ld::DIR_RD) M(ru, ld::DIR_RU)

#define LD_ROW1(SUF, DIR, T, NAME, MODEL) \
	ld::rounded1<T>("__nv_" #NAME "_" #SUF, __nv_##NAME##_##SUF, \
	    [](long double a) { const ld::Dir d = DIR; (void)d; return MODEL; }, DIR, kWide);
#define LD_ROW2(SUF, DIR, T, NAME, MODEL) \
	ld::rounded2<T>("__nv_" #NAME "_" #SUF, __nv_##NAME##_##SUF, \
	    [](long double a, long double b) { const ld::Dir d = DIR; (void)d; return MODEL; }, DIR, kWide);
#define LD_ROW3(SUF, DIR, T, NAME, MODEL) \
	ld::rounded3<T>("__nv_" #NAME "_" #SUF, __nv_##NAME##_##SUF, \
	    [](long double a, long double b, long double c) { const ld::Dir d = DIR; (void)d; return MODEL; }, DIR, kWide);

/* int -> float rows: the argument type is an integer.  Besides random values
 * of random bit length, it builds exact ties: a significand of the result
 * type, shifted up, plus half a unit in its last place, and the two values
 * either side of the tie. */
template <class A, class T, class F>
static void int_to_float(const char *name, F f, ld::Dir d)
{
	ld::Rng rng(0x5be0cd19137e2179ULL ^ ld::name_seed(name));
	const int mant = std::is_same<T, float>::value ? 24 : 53;
	const int width = (int)sizeof(A) * 8 - (std::is_signed<A>::value ? 1 : 0);
	int bad = 0;
	for (int i = 0; i < ld::EDGE_COUNT + ld::SAMPLES_PER_CASE * 2; i++) {
		A v = (A)(i < ld::EDGE_COUNT ? ld::EDGE_BITS[i] : rng.next() >> (rng.next() % 64));
		if (i % 4 == 3 && width > mant + 1) {
			int shift = 1 + (int)(rng.next() % (width - mant));
			uint64_t m = (rng.next() >> (64 - mant)) | (1ULL << (mant - 1));
			uint64_t tie = (m << shift) | (1ULL << (shift - 1));
			v = (A)(tie + (uint64_t)(int)(rng.next() % 3) - 1);	/* below, at, above the tie */
		}
		bad += !ld::same_value(f(v), ld::round_ext<T>({(long double)v, 0}, d));
	}
	ld::row_exact(name, bad);
}

template <class I> static I to_int_model(long double v, ld::Dir d)
{
	if (v != v)
		return 0;
	long double r;
	switch (d) {
	case ld::DIR_RZ: r = truncl(v); break;
	case ld::DIR_RD: r = floorl(v); break;
	case ld::DIR_RU: r = ceill(v); break;
	default: r = nearbyintl(v); break;
	}
	const long double lo = (long double)std::numeric_limits<I>::min();
	const long double hi = ldexpl(1.0L, std::numeric_limits<I>::digits);
	if (r <= lo)
		return std::numeric_limits<I>::min();
	if (r >= hi)
		return std::numeric_limits<I>::max();
	return (I)r;
}

template <class T, class I, class F>
static void float_to_int(const char *name, F f, ld::Dir d)
{
	ld::Rng rng(0x428a2f98d728ae22ULL ^ ld::name_seed(name));
	int bad = 0;
	ld::Range r = {-3.0e19L, 3.0e19L, ld::CLASS_ALL};
	ld::each_arg<T>(r, rng, [&](T x) { bad += !(f(x) == to_int_model<I>((long double)x, d)); });
	/* the halves, where nearest-even is decided, and the integer boundaries */
	const double halves[] = {0.5, 1.5, 2.5, -0.5, -1.5, -2.5, 0.49999999999999994, 4294967295.5,
	    2147483647.5, -2147483648.5, 9223372036854775807.0, 18446744073709551615.0, -1.0, 0.9999};
	for (double h : halves)
		bad += !(f((T)h) == to_int_model<I>((long double)(T)h, d));
	ld::row_exact(name, bad);
}

/* double arguments (so the value is not already a float), result float */
#define LD_D2F(SUF, DIR) \
	ld::rounded1<float, double>( \
	    "__nv_double2float_" #SUF, __nv_double2float_##SUF, [](long double a) { return ld::Ext{a, 0}; }, DIR, kWide);
#define LD_ROUND_INT_ROWS(SUF, DIR) \
	float_to_int<double, int>("__nv_double2int_" #SUF, __nv_double2int_##SUF, DIR); \
	float_to_int<double, unsigned>("__nv_double2uint_" #SUF, __nv_double2uint_##SUF, DIR); \
	float_to_int<double, long long>("__nv_double2ll_" #SUF, __nv_double2ll_##SUF, DIR); \
	float_to_int<double, unsigned long long>("__nv_double2ull_" #SUF, __nv_double2ull_##SUF, DIR); \
	float_to_int<float, int>("__nv_float2int_" #SUF, __nv_float2int_##SUF, DIR); \
	float_to_int<float, unsigned>("__nv_float2uint_" #SUF, __nv_float2uint_##SUF, DIR); \
	float_to_int<float, long long>("__nv_float2ll_" #SUF, __nv_float2ll_##SUF, DIR); \
	float_to_int<float, unsigned long long>("__nv_float2ull_" #SUF, __nv_float2ull_##SUF, DIR); \
	int_to_float<int, float>("__nv_int2float_" #SUF, __nv_int2float_##SUF, DIR); \
	int_to_float<unsigned, float>("__nv_uint2float_" #SUF, __nv_uint2float_##SUF, DIR); \
	int_to_float<long long, float>("__nv_ll2float_" #SUF, __nv_ll2float_##SUF, DIR); \
	int_to_float<unsigned long long, float>("__nv_ull2float_" #SUF, __nv_ull2float_##SUF, DIR); \
	int_to_float<long long, double>("__nv_ll2double_" #SUF, __nv_ll2double_##SUF, DIR); \
	int_to_float<unsigned long long, double>("__nv_ull2double_" #SUF, __nv_ull2double_##SUF, DIR);

/* binary16 reference: the value of a half code, and the nearest-even half. */
static long double half_value(unsigned h)
{
	unsigned exp = (h >> 10) & 0x1f, frac = h & 0x3ff;
	long double m = exp == 0 ? ldexpl((long double)frac, -24) : ldexpl((long double)(1024 + frac), (int)exp - 25);
	if (exp == 0x1f)
		m = frac ? NAN : INFINITY;
	return (h & 0x8000) ? -m : m;
}
static unsigned half_nearest(long double v)
{
	if (v != v)
		return 0x7e00;
	unsigned sign = std::signbit(v) ? 0x8000 : 0;
	long double a = fabsl(v);
	if (a >= 65520.0L)	/* halfway between the largest half and 2^16 */
		return sign | 0x7c00;
	unsigned lo = 0, hi = 0x7bff;	/* the largest i with half_value(i) <= a */
	while (lo < hi) {
		unsigned mid = (lo + hi + 1) / 2;
		if (half_value(mid) <= a)
			lo = mid;
		else
			hi = mid - 1;
	}
	if (lo == 0x7bff)
		return sign | lo;
	long double dl = a - half_value(lo), dh = half_value(lo + 1) - a;
	unsigned pick = dl < dh ? lo : dl > dh ? lo + 1 : ((lo & 1) ? lo + 1 : lo);
	return sign | pick;
}

static void run_half()
{
	int bad = 0;
	for (unsigned h = 0; h < 0x10000; h++)
		bad += !ld::same_value(__nv_half2float((unsigned short)h), (float)half_value(h));
	ld::row_exact("__nv_half2float", bad);
	bad = 0;
	ld::Rng rng(0xab1c5ed5da6d8118ULL);
	ld::Range r = {-70000.0L, 70000.0L, ld::CLASS_ALL};
	auto check = [&](float x) {
		unsigned want = half_nearest((long double)x), got = __nv_float2half_rn(x);
		bool nan_ok = x != x && (got & 0x7c00) == 0x7c00 && (got & 0x3ff);
		bad += !(got == want || nan_ok);
	};
	ld::each_arg<float>(r, rng, check);
	for (int i = 0; i < 20000; i++) {	/* the small range, where the subnormals and the ties are */
		check((float)((rng.unit() - 0.5L) * ldexpl(1.0L, -(int)(rng.next() % 28))));
		check((float)half_value((unsigned)(rng.next() & 0x7bff)) * (1.0f + 1.0f / 4096.0f));
	}
	check(65519.99f); check(65520.0f); check(-65520.0f); check(5.9604645e-8f); check(2.9802322e-8f);
	ld::row_exact("__nv_float2half_rn", bad);
}

/* The bits are put into a float or double by memcpy in the test, so the
 * function under test is compared with a reading it does not share. */
template <class T, class A> static T from_bits(A a) { T t; std::memcpy(&t, &a, sizeof t); return t; }

static void run_bitcast()
{
	ld::exact1<unsigned>("__nv_float_as_uint", [](unsigned a) { return __nv_float_as_uint(from_bits<float>(a)); }, [](unsigned a) { return a; });
	ld::exact1<int>("__nv_float_as_int", [](int a) { return __nv_float_as_int(from_bits<float>(a)); }, [](int a) { return a; });
	ld::exact1<unsigned>("__nv_int_as_float", [](unsigned a) { return (unsigned)ld::same_value(__nv_int_as_float((int)a), from_bits<float>(a)); }, [](unsigned) { return 1u; });
	ld::exact1<unsigned>("__nv_uint_as_float", [](unsigned a) { return (unsigned)ld::same_value(__nv_uint_as_float(a), from_bits<float>(a)); }, [](unsigned) { return 1u; });
	ld::exact1<unsigned long long>("__nv_double_as_longlong", [](unsigned long long a) { return __nv_double_as_longlong(from_bits<double>(a)); }, [](unsigned long long a) { return a; });
	ld::exact1<unsigned long long>("__nv_longlong_as_double", [](unsigned long long a) { return (unsigned long long)ld::same_value(__nv_longlong_as_double((long long)a), from_bits<double>(a)); }, [](unsigned long long) { return 1ULL; });
	ld::exact1<unsigned long long>("__nv_double2hiint", [](unsigned long long a) { return (unsigned long long)(unsigned)__nv_double2hiint(from_bits<double>(a)); }, [](unsigned long long a) { return a >> 32; });
	ld::exact1<unsigned long long>("__nv_double2loint", [](unsigned long long a) { return (unsigned long long)(unsigned)__nv_double2loint(from_bits<double>(a)); }, [](unsigned long long a) { return a & 0xffffffffULL; });
	ld::exact1<unsigned long long>("__nv_hiloint2double", [](unsigned long long a) { double d = __nv_hiloint2double((int)(a >> 32), (int)a); unsigned long long r; std::memcpy(&r, &d, 8); return r; }, [](unsigned long long a) { return a; });
}

static void run_convert()
{
	LD_DIRS(LD_ROW2, float, fadd, ld::ext_add(a, b, d))
	LD_DIRS(LD_ROW2, float, fsub, ld::ext_add(a, -b, d))
	LD_DIRS(LD_ROW2, float, fmul, ld::ext_mul(a, b))
	LD_DIRS(LD_ROW2, float, fdiv, ld::ext_div(a, b))
	LD_DIRS(LD_ROW1, float, frcp, ld::ext_rcp(a))
	LD_DIRS(LD_ROW1, float, fsqrt, ld::ext_sqrt(a))
	LD_DIRS(LD_ROW3, float, fmaf, ld::ext_fma(a, b, c, d))
	LD_DIRS(LD_ROW3, float, fmaf_ieee, ld::ext_fma(a, b, c, d))
	LD_DIRS(LD_ROW2, double, dadd, ld::ext_add(a, b, d))
	LD_DIRS(LD_ROW2, double, dsub, ld::ext_add(a, -b, d))
	LD_DIRS(LD_ROW2, double, dmul, ld::ext_mul(a, b))
	LD_DIRS(LD_ROW2, double, ddiv, ld::ext_div(a, b))
	LD_DIRS(LD_ROW1, double, drcp, ld::ext_rcp(a))
	LD_DIRS(LD_ROW1, double, dsqrt, ld::ext_sqrt(a))
	LD_DIRS(LD_ROW3, double, fma, ld::ext_fma(a, b, c, d))
	LD_DIRS0(LD_D2F)
	LD_DIRS0(LD_ROUND_INT_ROWS)
	/* 1/sqrt(x), correctly rounded: the quad value is the reference */
	{
		ld::Rng rng(0x7137449123ef65cdULL);
		int bad = 0;
		ld::Range r = {1.0e-45L, 3.0e38L, ld::CLASS_ALL};
		ld::each_arg<float>(r, rng, [&](float x) {
			long double q = x > 0 && std::isfinite(x) ? 1.0L / sqrtl((long double)x) : (x == 0 ? (std::signbit(x) ? -INFINITY : INFINITY) : (x != x || x < 0 ? NAN : 0.0L));
			bad += !ld::same_value(__nv_frsqrt_rn(x), (float)q);
		});
		ld::row_exact("__nv_frsqrt_rn", bad);
	}
	{
		/* the exact residual that decides a rounding of 1/sqrt, on known answers */
		struct { double a, t; int want; } k[] = {
			{4.0, 0.5, 0}, {4.0, 0.5000001, 1}, {4.0, 0.4999999, -1}, {1.0, 1.0, 0},
			{2.0, 0.7071067811865476, 1}, {2.0, 0.7071067811865475, -1}, {0.25, 2.0, 0},
			{9.0, 0.3333333333333333, -1}, {9.0, 0.33333333333333337, 1}
		};
		int bad = 0;
		for (auto &c : k)
			bad += cn_rsqrt_residual_sign(c.a, c.t) != c.want;
		ld::row_exact("cn_rsqrt_residual_sign (known answers)", bad);
	}
	ld::exact1<int>("__nv_int2double_rn", [](int a) { return (long long)__nv_int2double_rn(a); }, [](int a) { return (long long)a; });
	ld::exact1<unsigned>("__nv_uint2double_rn", [](unsigned a) { return (long long)__nv_uint2double_rn(a); }, [](unsigned a) { return (long long)a; });
	run_half();
	run_bitcast();
}
