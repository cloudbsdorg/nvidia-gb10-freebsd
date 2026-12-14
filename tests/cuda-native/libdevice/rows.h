/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rows.h - the macros the case files of the libdevice suite write their rows
 * with (Track #2433, S4b).  ULP1(T, FN, REF, LO, HI, CLASSES, BOUND) checks
 * FN over the classes with the long double expression REF of x against the
 * bound in ulp; the _NAMED forms take the row name as a string.
 */
#ifndef LIBDEVICE_ROWS_H_
#define LIBDEVICE_ROWS_H_

#include "libdevice/harness_round.h"

namespace ld {
enum { ALL_CLASSES = CLASS_ALL };
}

#define ULP1_NAMED(T, NAME, FN, REF, LO, HI, CLASSES, BOUND) \
	ld::run1<T>(NAME, [](T x) { return FN(x); }, [](long double x) { return (REF); }, \
	    ld::Range{LO, HI, (unsigned)(CLASSES)}, BOUND);
#define ULP1(T, FN, REF, LO, HI, CLASSES, BOUND) ULP1_NAMED(T, #FN, FN, REF, LO, HI, CLASSES, BOUND)
#define ULP2_NAMED(T, NAME, FN, REF, LO, HI, CLASSES, YLO, YHI, BOUND) \
	ld::run2<T>(NAME, [](T x, T y) { return FN(x, y); }, [](long double x, long double y) { return (REF); }, \
	    ld::Range{LO, HI, (unsigned)(CLASSES)}, ld::Range{YLO, YHI, (unsigned)(CLASSES)}, BOUND);
#define ULP2(T, FN, REF, LO, HI, CLASSES, YLO, YHI, BOUND) ULP2_NAMED(T, #FN, FN, REF, LO, HI, CLASSES, YLO, YHI, BOUND)

/* x over a range with an integer n: y of ULP2 is truncated to an int */
#define ULP2_INT(T, FN, REF, LO, HI, BOUND) \
	ld::run2<T>(#FN, [](T x, T y) { int n = (int)y; return FN(x, n); }, \
	    [](long double x, long double y) { int n = (int)y; (void)n; return (REF); }, \
	    ld::Range{LO, HI, (unsigned)ld::CLASS_ALL}, ld::Range{-20.0L, 20.0L, (unsigned)ld::CLASS_NORMAL}, BOUND);

/* Bit-exact rows: the result must be the same value as the reference cast to
 * the type, a NaN for a NaN and a zero of the same sign. */
namespace ld {
template <class T, class F, class R> void same1(const char *name, F f, R ref, Range r)
{
	Rng rng(0x6c62272e07bb0142ULL ^ name_seed(name));
	int bad = 0;
	each_arg<T>(r, rng, [&](T x) { bad += !same_value_t<T>(f(x), (T)ref((long double)x)); });
	row_exact(name, bad);
}
template <class T, class F, class R> void same2(const char *name, F f, R ref, Range rx, Range ry)
{
	Rng rng(0x62b821756295c58dULL ^ name_seed(name));
	int bad = 0;
	each_pair<T>(rx, ry, rng, [&](T x, T y) { bad += !same_value_t<T>(f(x, y), (T)ref((long double)x, (long double)y)); });
	row_exact(name, bad);
}
}	/* namespace ld */

#define SAME1_NAMED(T, NAME, FN, REF, LO, HI, CLASSES) \
	ld::same1<T>(NAME, [](T x) { return FN(x); }, [](long double x) { return (REF); }, ld::Range{LO, HI, (unsigned)(CLASSES)});
#define SAME1(T, FN, REF, LO, HI, CLASSES) SAME1_NAMED(T, #FN, FN, REF, LO, HI, CLASSES)
#define SAME2(T, FN, REF, LO, HI, CLASSES, YLO, YHI) \
	ld::same2<T>(#FN, [](T x, T y) { return FN(x, y); }, [](long double x, long double y) { return (REF); }, \
	    ld::Range{LO, HI, (unsigned)(CLASSES)}, ld::Range{YLO, YHI, (unsigned)(CLASSES)});

/* A row whose bound depends on the argument (the approximate functions state
 * theirs as 2 + floor(|k x|) ulp and the like).  err is in ulp or absolute as
 * the error lambda says; the row passes when err <= bound(x) everywhere and
 * reports the largest err / bound (a ratio, in the max column, against 1). */
namespace ld {
template <class T, class F, class E, class B>
void run1_var(const char *name, F f, E err, B bound, Range r)
{
	Rng rng(0x3a5ULL ^ name_seed(name));
	double worst_ratio = 0;
	long double worst_x = 0;
	each_arg<T>(r, rng, [&](T x) {
		double e = err(f(x), (long double)x), b = bound((double)x);
		double ratio = (e != e) ? INFINITY : (b > 0 ? e / b : (e > 0 ? INFINITY : 0));
		if (ratio > worst_ratio || ratio != ratio) {
			worst_ratio = ratio;
			worst_x = (long double)x;
		}
	});
	row_ratio(name, worst_ratio, worst_ratio <= 1.0);
	if (worst_ratio > 1.0)
		std::printf("     worst at x=%.21Lg\n", worst_x);
}
}	/* namespace ld */

/* An absolute-error row: the bound is |got - ref|, for the functions the API
 * bounds that way (the Bessel functions away from the origin). */
namespace ld {
template <class T, class F, class R> void run1_abs(const char *name, F f, R ref, Range r, double bound)
{
	Rng rng(0x7f4a7c15ULL ^ name_seed(name));
	Worst w;
	each_arg<T>(r, rng, [&](T x) {
		long double want = ref((long double)x);
		T got = f(x);
		double e = (ld::is_nan(want) || ld::is_inf(want)) ? ulp_error<T>(got, want) * 1e300
		    : (long double)fabsl((long double)got - want) > 0 ? (double)fabsl((long double)got - want) : 0.0;
		if (ld::is_nan(got) != ld::is_nan(want))
			e = INFINITY;
		w.note(e, (long double)x);
	});
	row_worst(name, w, bound);
}
}	/* namespace ld */
#define ABS1_NAMED(T, NAME, FN, REF, LO, HI, CLASSES, BOUND) \
	ld::run1_abs<T>(NAME, [](T x) { return FN(x); }, [](long double x) { return (REF); }, \
	    ld::Range{LO, HI, (unsigned)(CLASSES)}, BOUND);

#define ULPVAR1(T, FN, REF, LO, HI, CLASSES, BOUNDEXPR) \
	ld::run1_var<T>(#FN, [](T x) { return FN(x); }, \
	    [](T got, long double x) { return ld::ulp_error<T>(got, (REF)); }, \
	    [](double x) { return (BOUNDEXPR); }, ld::Range{LO, HI, (unsigned)(CLASSES)});
#define ABSVAR1(T, NAME, FN, REF, LO, HI, CLASSES, BOUNDEXPR) \
	ld::run1_var<T>(NAME, [](T x) { return FN(x); }, \
	    [](T got, long double x) { long double w = (REF); return (double)fabsl((long double)got - w); }, \
	    [](double x) { return (BOUNDEXPR); }, ld::Range{LO, HI, (unsigned)(CLASSES)});

#endif /* LIBDEVICE_ROWS_H_ */
