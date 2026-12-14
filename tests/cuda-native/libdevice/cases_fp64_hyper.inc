/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_fp64_hyper.inc - hyperbolic, inverse hyperbolic, root and norm
 * functions in double against a quad precision reference at the bounds of
 * the CUDA Math API (sinh 2, cosh 1, tanh 1, asinh 3, acosh 3, atanh 2,
 * sqrt 0, rsqrt 1, cbrt 1, rcbrt 1, hypot 2, rhypot 1, norm3d 2, norm4d 2,
 * rnorm3d 1, rnorm4d 1).
 */

#include "libdevice/rows.h"

/* norm over a vector of n doubles drawn from a wide range, against quad. */
template <class F, class M>
static void norm_rows(const char *name, int n, F f, M model, double bound)
{
	ld::Rng rng(0x3f84d5b5b5470917ULL ^ ld::name_seed(name));
	ld::Worst w;
	for (int i = 0; i < ld::SAMPLES_PER_CASE; i++) {
		double v[4];
		long double scale = ldexpl(1.0L, (int)(rng.next() % 600) - 300);
		for (int k = 0; k < n; k++)
			v[k] = (double)((rng.unit() - 0.5L) * 2 * scale * powl(2.0L, -8.0L * (long double)(k > 0 && (i % 3 == 0))));
		long double q[4] = {v[0], v[1], v[2], v[3]};
		w.note(ld::ulp_error<double>(f(v), model(q)), v[0], v[1], v[2], v[3]);
	}
	ld::row_worst(name, w, bound);
}

static void run_fp64_hyper()
{
	using namespace ld;
	ULP1(double, __nv_sinh, sinhl(x), -720.0L, 720.0L, ALL_CLASSES, 2)
	ULP1(double, __nv_cosh, coshl(x), -720.0L, 720.0L, ALL_CLASSES, 1)
	ULP1(double, __nv_tanh, tanhl(x), -25.0L, 25.0L, ALL_CLASSES, 1)
	ULP1_NAMED(double, "__nv_sinh (small)", __nv_sinh, sinhl(x), -1.0L, 1.0L, CLASS_NORMAL, 2)
	ULP1_NAMED(double, "__nv_tanh (small)", __nv_tanh, tanhl(x), -1.0L, 1.0L, CLASS_NORMAL, 1)
	ULP1(double, __nv_asinh, asinhl(x), -1.0e300L, 1.0e300L, ALL_CLASSES, 3)
	ULP1(double, __nv_acosh, acoshl(x), 0.5L, 1.0e300L, ALL_CLASSES, 3)
	ULP1(double, __nv_atanh, atanhl(x), -1.0L, 1.0L, ALL_CLASSES, 2)
	ULP1_NAMED(double, "__nv_asinh (small)", __nv_asinh, asinhl(x), -1.0L, 1.0L, CLASS_NORMAL, 3)
	ULP1_NAMED(double, "__nv_acosh (near 1)", __nv_acosh, acoshl(x), 1.0L, 1.01L, CLASS_NORMAL, 3)
	ULP1_NAMED(double, "__nv_atanh (near 1)", __nv_atanh, atanhl(x), 0.99L, 1.0L, CLASS_NORMAL, 2)
	ULP1(double, __nv_sqrt, sqrtl(x), 0.0L, 1.0e300L, ALL_CLASSES, 0.5)
	ULP1(double, __nv_rsqrt, 1.0L / sqrtl(x), 1.0e-300L, 1.0e300L, ALL_CLASSES, 1)
	ULP1(double, __nv_cbrt, cbrtl(x), -1.0e300L, 1.0e300L, ALL_CLASSES, 1)
	ULP1(double, __nv_rcbrt, 1.0L / cbrtl(x), -1.0e300L, 1.0e300L, ALL_CLASSES, 1)
	ULP2(double, __nv_hypot, hypotl(x, y), -1.0e300L, 1.0e300L, ALL_CLASSES, -1.0e300L, 1.0e300L, 2)
	ULP2(double, __nv_rhypot, 1.0L / hypotl(x, y), -1.0e150L, 1.0e150L, ALL_CLASSES, -1.0e150L, 1.0e150L, 1)
	norm_rows("__nv_norm3d", 3, [](double *v) { return __nv_norm3d(v[0], v[1], v[2]); },
	    [](long double *q) { return sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); }, 2);
	norm_rows("__nv_norm4d", 4, [](double *v) { return __nv_norm4d(v[0], v[1], v[2], v[3]); },
	    [](long double *q) { return sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); }, 2);
	norm_rows("__nv_rnorm3d", 3, [](double *v) { return __nv_rnorm3d(v[0], v[1], v[2]); },
	    [](long double *q) { return 1.0L / sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); }, 1);
	norm_rows("__nv_rnorm4d", 4, [](double *v) { return __nv_rnorm4d(v[0], v[1], v[2], v[3]); },
	    [](long double *q) { return 1.0L / sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); }, 1);
	norm_rows("__nv_norm (n = 3)", 3, [](double *v) { return __nv_norm(3, v); },
	    [](long double *q) { return sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); }, 2);
	norm_rows("__nv_rnorm (n = 4)", 4, [](double *v) { return __nv_rnorm(4, v); },
	    [](long double *q) { return 1.0L / sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); }, 1);
	{
		/* rcp64h: the upper half of 1/x: the low word is zero and the value within 2^-20 */
		Rng rng(0x9a1ULL);
		int bad = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			double x = (double)((rng.unit() + 0.1L) * ldexpl(1.0L, (int)(rng.next() % 200) - 100));
			double r = __nv_rcp64h(x);
			uint64_t b;
			std::memcpy(&b, &r, 8);
			bad += (b & 0xffffffffULL) != 0 || fabs((r - 1.0 / x) * x) > 0x1p-20;
		}
		row_exact("__nv_rcp64h", bad);
	}
	{
		/* the special values: an infinity wins over a NaN, an empty vector */
		double inf = INFINITY, nan = NAN, v1[2] = {nan, inf}, v2[2] = {nan, 1.0}, z[2] = {0.0, 0.0};
		int bad = 0;
		bad += !(__nv_hypot(nan, inf) == inf && __nv_hypot(-inf, 1.0) == inf);
		bad += !std::isnan(__nv_hypot(nan, 1.0));
		bad += !(__nv_rhypot(inf, nan) == 0.0 && __nv_rhypot(0.0, -0.0) == inf);
		bad += !(__nv_norm(2, v1) == inf && std::isnan(__nv_norm(2, v2)) && __nv_norm(2, z) == 0.0);
		bad += !(__nv_norm(0, v1) == 0.0 && __nv_rnorm(0, v1) == inf && __nv_rnorm(2, z) == inf);
		row_exact("norm functions (special values)", bad);
	}
}
