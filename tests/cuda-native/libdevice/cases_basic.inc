/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_basic.inc - the exact functions of the float and double libraries:
 * rounding to integral values, fmod and remainder, scaling, classification.
 * Each result must equal the reference value exactly, with the zero signs
 * and the NaNs of C99 Annex F and the CUDA Math API.
 */

#include "libdevice/rows.h"

/* the reference rounding of a quad to an integer-valued double of type T */
#define BASIC_BOTH(T, SUF, FSUF) \
	SAME1(T, __nv_##FSUF##abs##SUF, fabsl(x), -1.0e30L, 1.0e30L, ld::ALL_CLASSES) \
	SAME1(T, __nv_ceil##SUF, ceill(x), -1.0e12L, 1.0e12L, ld::ALL_CLASSES) \
	SAME1(T, __nv_floor##SUF, floorl(x), -1.0e12L, 1.0e12L, ld::ALL_CLASSES) \
	SAME1(T, __nv_trunc##SUF, truncl(x), -1.0e12L, 1.0e12L, ld::ALL_CLASSES) \
	SAME1(T, __nv_rint##SUF, rintl(x), -1.0e12L, 1.0e12L, ld::ALL_CLASSES) \
	SAME1(T, __nv_nearbyint##SUF, nearbyintl(x), -1.0e12L, 1.0e12L, ld::ALL_CLASSES) \
	SAME1(T, __nv_round##SUF, roundl(x), -1.0e12L, 1.0e12L, ld::ALL_CLASSES) \
	SAME1_NAMED(T, "__nv_round" #SUF " (halves)", __nv_round##SUF, roundl(x), -50.0L, 50.0L, ld::CLASS_NORMAL) \
	SAME2(T, __nv_copysign##SUF, copysignl(x, y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -1.0e30L, 1.0e30L) \
	SAME2(T, __nv_fmax##SUF, fmaxl(x, y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -1.0e30L, 1.0e30L) \
	SAME2(T, __nv_fmin##SUF, fminl(x, y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -1.0e30L, 1.0e30L) \
	SAME2(T, __nv_fdim##SUF, ld::fdim_model(x, y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -1.0e30L, 1.0e30L) \
	SAME2(T, __nv_fmod##SUF, fmodl(x, y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -1.0e10L, 1.0e10L) \
	SAME2(T, __nv_remainder##SUF, remainderl(x, y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -1.0e10L, 1.0e10L) \
	SAME2(T, __nv_nextafter##SUF, (long double)ld::nextafter_model<T>((T)x, (T)y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -1.0e30L, 1.0e30L) \
	SAME2_Y(T, __nv_ldexp##SUF, ld::ldexp_model<T>(x, y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -300.0L, 300.0L) \
	SAME2_Y(T, __nv_scalbn##SUF, ld::ldexp_model<T>(x, y), -1.0e30L, 1.0e30L, ld::ALL_CLASSES, -300.0L, 300.0L)

/* the second argument is an int exponent, carried in the type and truncated: only normal values */
#define SAME2_Y(T, FN, REF, LO, HI, CLASSES, YLO, YHI) \
	ld::same2<T>(#FN, [](T x, T y) { return FN(x, (int)y); }, [](long double x, long double y) { return (REF); }, \
	    ld::Range{LO, HI, (unsigned)(CLASSES)}, ld::Range{YLO, YHI, (unsigned)ld::CLASS_NORMAL});

namespace ld {
inline long double fdim_model(long double x, long double y)
{
	if (x != x || y != y)
		return NAN;
	return x > y ? x - y : 0.0L;
}
template <class T> T nextafter_model(T x, T y) { return std::nextafter(x, y); }
/* y is a double carrying an int exponent */
template <class T> long double ldexp_model(long double x, long double y) { return ldexpl(x, (int)y); }
}

static void run_basic()
{
	using namespace ld;
	BASIC_BOTH(double, , f)
	BASIC_BOTH(float, f, f)
	{
		/* fma against the exact-rounding model, three arguments */
		Rng rng(0x39b2a1c0ULL);
		int bad = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			double a = (double)((rng.unit() - 0.5L) * 2e3L), b = (double)((rng.unit() - 0.5L) * 2e3L);
			double c = (i & 1) ? -a * b + (double)((rng.unit() - 0.5L) * 1e-9L) : (double)((rng.unit() - 0.5L) * 1e6L);
			bad += !same_value(__nv_fma(a, b, c), round_ext<double>(ext_fma(a, b, c, DIR_RN), DIR_RN));
			float fa = (float)a, fb = (float)b, fc = (float)c;
			bad += !same_value(__nv_fmaf(fa, fb, fc), round_ext<float>(ext_fma(fa, fb, fc, DIR_RN), DIR_RN));
		}
		row_exact("__nv_fma, __nv_fmaf", bad);
	}
	/* remquo: the remainder, the sign and the low three bits of the quotient */
	{
		Rng rng(0x7e1a5ULL);
		int bad = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			double x = (double)((rng.unit() - 0.5L) * ldexpl(1.0L, (int)(rng.next() % 80) - 20));
			double y = (double)((rng.unit() - 0.5L) * ldexpl(1.0L, (int)(rng.next() % 40) - 10));
			if (y == 0)
				continue;
			int q = 0, ql = 0;
			double r = __nv_remquo(x, y, &q);
			long double rl = remquol((long double)x, (long double)y, &ql);
			bad += !same_value(r, (double)rl);
			bad += !((q & 7) == (ql & 7) && ((q < 0) == (ql < 0) || (ql & 0x7fffffff) == 0));
			int qf = 12345, qlf = 0;		/* a value the call must overwrite */
			float fr = __nv_remquof((float)x, (float)y, &qf);
			long double fl = remquol((long double)(float)x, (long double)(float)y, &qlf);
			bad += !same_value(fr, (float)fl);
			bad += !((qf & 7) == (qlf & 7) && ((qf < 0) == (qlf < 0) || (qlf & 0x7fffffff) == 0));
		}
		row_exact("__nv_remquo, __nv_remquof", bad);
	}
	/* frexp, modf, ilogb, logb */
	{
		Rng rng(0x51ab4ULL);
		int bad = 0;
		Range r = {-1.0e30L, 1.0e30L, CLASS_ALL};
		each_arg<double>(r, rng, [&](double x) {
			int e = -77, el = -77;
			double m = __nv_frexp(x, &e);
			long double ml = frexpl((long double)x, &el);
			bad += !same_value(m, (double)ml);
			if (std::isfinite(x))
				bad += e != el;
			double ip = 0, ipl;
			double f = __nv_modf(x, &ip);
			long double ipq;
			long double fq = modfl((long double)x, &ipq);
			ipl = (double)ipq;
			bad += !same_value(f, (double)fq) || !same_value(ip, ipl);
			int il = __nv_ilogb(x);
			int want = x != x ? INT_MIN : std::isinf(x) ? INT_MAX : x == 0 ? INT_MIN : ilogbl((long double)x);
			bad += il != want;
			double lb = __nv_logb(x);
			double wl = x != x ? x : std::isinf(x) ? INFINITY : x == 0 ? -INFINITY : (double)ilogbl((long double)x);
			bad += !same_value(lb, wl);
			bad += (__nv_isnand(x) != std::isnan(x)) + (__nv_isinfd(x) != std::isinf(x)) +
			    (__nv_isfinited(x) != std::isfinite(x)) + (__nv_signbitd(x) != (int)std::signbit(x));
		});
		each_arg<float>(r, rng, [&](float x) {
			int e = -77, el = -77;
			float m = __nv_frexpf(x, &e);
			long double ml = frexpl((long double)x, &el);
			bad += !same_value(m, (float)ml);
			if (std::isfinite(x))
				bad += e != el;
			float ip = 0;
			float f = __nv_modff(x, &ip);
			long double ipq;
			long double fq = modfl((long double)x, &ipq);
			bad += !same_value(f, (float)fq) || !same_value(ip, (float)ipq);
			int want = x != x ? INT_MIN : std::isinf(x) ? INT_MAX : x == 0 ? INT_MIN : ilogbl((long double)x);
			bad += __nv_ilogbf(x) != want;
			float wl = x != x ? x : std::isinf(x) ? INFINITY : x == 0 ? -INFINITY : (float)ilogbl((long double)x);
			bad += !same_value(__nv_logbf(x), wl);
			bad += (__nv_isnanf(x) != std::isnan(x)) + (__nv_isinff(x) != std::isinf(x)) +
			    (__nv_finitef(x) != std::isfinite(x)) + (__nv_signbitf(x) != (int)std::signbit(x));
			float s = __nv_saturatef(x);
			bad += !same_value(s, x != x || x < 0 ? 0.0f : (x > 1 ? 1.0f : x));
		});
		row_exact("frexp, modf, ilogb, logb, predicates, saturatef", bad);
	}
	{
		/* llrint, llround in range; ties */
		Rng rng(0x2f1c3ULL);
		int bad = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			double x = (double)((rng.unit() - 0.5L) * 1.0e15L);
			if (i % 3 == 0)
				x = std::floor(x) + 0.5;
			bad += __nv_llrint(x) != llrintl((long double)x);
			bad += __nv_llround(x) != llroundl((long double)x);
			bad += __nv_llrintf((float)x) != llrintl((long double)(float)x);
			bad += __nv_llroundf((float)x) != llroundl((long double)(float)x);
		}
		row_exact("__nv_llrint, __nv_llround (both types)", bad);
		bad = !std::isnan(__nv_nan((const signed char *)"")) + !std::isnan(__nv_nanf((const signed char *)"7"));
		row_exact("__nv_nan, __nv_nanf", bad);
	}
}
