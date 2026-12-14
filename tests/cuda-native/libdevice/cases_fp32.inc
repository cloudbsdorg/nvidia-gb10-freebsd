/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_fp32.inc - the single precision math functions against a quad
 * precision reference, at the bounds of the CUDA Math API (CUDA C++
 * Programming Guide, Mathematical Functions appendix, Standard functions and
 * the non-standard table): exp 2, exp2 2, exp10 2, expm1 1, log 1, log2 1,
 * log10 2, log1p 1, sin 2, cos 2, tan 4, asin 2, acos 2, atan 2, atan2 3,
 * sinh 3, cosh 2, tanh 2, asinh 3, acosh 4, atanh 3, pow 4, cbrt 1, hypot 3,
 * rcbrt 1, rsqrt 2, rhypot 2, sinpi 1, cospi 1, norm3d 3, norm4d 3,
 * rnorm3d 2, rnorm4d 2, sqrt 0.
 */

#include "libdevice/rows.h"

static const long double kPiF = 3.14159265358979323846264338327950288L;

static long double ref_pi_trig_f(long double x, bool want_sin)
{
	long double n = rintl(2 * x), f = x - n / 2;
	int q = (int)fmodl(fabsl(n), 4.0L);
	if (n < 0 && q)
		q = 4 - q;
	long double s = sinl(kPiF * f), c = cosl(kPiF * f);
	long double sr, cr;
	switch (q) {
	case 0: sr = s; cr = c; break;
	case 1: sr = c; cr = -s; break;
	case 2: sr = -s; cr = -c; break;
	default: sr = -c; cr = s; break;
	}
	return want_sin ? sr : cr;
}

template <class F, class M>
static void normf_rows(const char *name, int n, F f, M model, double bound)
{
	ld::Rng rng(0x6a09e667f3bcc908ULL ^ ld::name_seed(name));
	ld::Worst w;
	for (int i = 0; i < ld::SAMPLES_PER_CASE; i++) {
		float v[4];
		long double scale = ldexpl(1.0L, (int)(rng.next() % 100) - 50);
		for (int k = 0; k < n; k++)
			v[k] = (float)((rng.unit() - 0.5L) * 2 * scale * (k > 0 && i % 3 == 0 ? 0.001L : 1.0L));
		long double q[4] = {v[0], v[1], v[2], v[3]};
		w.note(ld::ulp_error<float>(f(v), model(q)), v[0], v[1], v[2], v[3]);
	}
	ld::row_worst(name, w, bound);
}

static void run_fp32()
{
	using namespace ld;
	ULP1(float, __nv_expf, expl(x), -105.0L, 89.5L, ALL_CLASSES, 2)
	ULP1(float, __nv_exp2f, exp2l(x), -150.0L, 129.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_exp10f, powl(10.0L, x), -46.0L, 39.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_expm1f, expm1l(x), -20.0L, 89.5L, ALL_CLASSES, 1)
	ULP1(float, __nv_logf, logl(x), 1.0e-38L, 3.4e38L, ALL_CLASSES, 1)
	ULP1(float, __nv_log2f, log2l(x), 1.0e-38L, 3.4e38L, ALL_CLASSES, 1)
	ULP1(float, __nv_log10f, log10l(x), 1.0e-38L, 3.4e38L, ALL_CLASSES, 2)
	ULP1(float, __nv_log1pf, log1pl(x), -1.0L, 1.0e10L, ALL_CLASSES, 1)
	ULP1(float, __nv_sinf, sinl(x), -1000.0L, 1000.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_cosf, cosl(x), -1000.0L, 1000.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_tanf, tanl(x), -1000.0L, 1000.0L, ALL_CLASSES, 4)
	ULP1_NAMED(float, "__nv_sinf (huge)", __nv_sinf, sinl(x), -3.0e38L, 3.0e38L, CLASS_NORMAL | CLASS_LARGE, 2)
	ULP1_NAMED(float, "__nv_cosf (huge)", __nv_cosf, cosl(x), -3.0e38L, 3.0e38L, CLASS_NORMAL | CLASS_LARGE, 2)
	ULP1_NAMED(float, "__nv_tanf (huge)", __nv_tanf, tanl(x), -3.0e38L, 3.0e38L, CLASS_NORMAL | CLASS_LARGE, 4)
	ULP1(float, __nv_asinf, asinl(x), -1.0L, 1.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_acosf, acosl(x), -1.0L, 1.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_atanf, atanl(x), -1.0e5L, 1.0e5L, ALL_CLASSES, 2)
	ULP2(float, __nv_atan2f, atan2l(x, y), -1.0e5L, 1.0e5L, ALL_CLASSES, -1.0e5L, 1.0e5L, 3)
	ULP1(float, __nv_sinhf, sinhl(x), -90.0L, 90.0L, ALL_CLASSES, 3)
	ULP1(float, __nv_coshf, coshl(x), -90.0L, 90.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_tanhf, tanhl(x), -12.0L, 12.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_asinhf, asinhl(x), -1.0e30L, 1.0e30L, ALL_CLASSES, 3)
	ULP1(float, __nv_acoshf, acoshl(x), 0.5L, 1.0e30L, ALL_CLASSES, 4)
	ULP1(float, __nv_atanhf, atanhl(x), -1.0L, 1.0L, ALL_CLASSES, 3)
	ULP2(float, __nv_powf, powl(x, y), 0.0L, 100.0L, ALL_CLASSES, -20.0L, 20.0L, 4)
	ULP2_NAMED(float, "__nv_powf (negative base)", __nv_powf, powl(x, y), -100.0L, 100.0L, ALL_CLASSES, -20.0L, 20.0L, 4)
	ULP2_INT(float, __nv_powif, powl(x, (long double)n), -20.0L, 20.0L, 4)
	ULP1(float, __nv_sqrtf, sqrtl(x), 0.0L, 3.0e38L, ALL_CLASSES, 0.5)
	ULP1(float, __nv_rsqrtf, 1.0L / sqrtl(x), 1.0e-38L, 3.0e38L, ALL_CLASSES, 2)
	ULP1(float, __nv_cbrtf, cbrtl(x), -3.0e38L, 3.0e38L, ALL_CLASSES, 1)
	ULP1(float, __nv_rcbrtf, 1.0L / cbrtl(x), -3.0e38L, 3.0e38L, ALL_CLASSES, 1)
	ULP2(float, __nv_hypotf, hypotl(x, y), -3.0e38L, 3.0e38L, ALL_CLASSES, -3.0e38L, 3.0e38L, 3)
	ULP2(float, __nv_rhypotf, 1.0L / hypotl(x, y), -1.0e19L, 1.0e19L, ALL_CLASSES, -1.0e19L, 1.0e19L, 2)
	ULP1(float, __nv_sinpif, ref_pi_trig_f(x, true), -1000.0L, 1000.0L, CLASS_NORMAL | CLASS_ZERO | CLASS_SUBNORMAL, 1)
	ULP1(float, __nv_cospif, ref_pi_trig_f(x, false), -1000.0L, 1000.0L, CLASS_NORMAL | CLASS_ZERO | CLASS_SUBNORMAL, 1)
	normf_rows("__nv_norm3df", 3, [](float *v) { return __nv_norm3df(v[0], v[1], v[2]); },
	    [](long double *q) { return sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); }, 3);
	normf_rows("__nv_norm4df", 4, [](float *v) { return __nv_norm4df(v[0], v[1], v[2], v[3]); },
	    [](long double *q) { return sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); }, 3);
	normf_rows("__nv_rnorm3df", 3, [](float *v) { return __nv_rnorm3df(v[0], v[1], v[2]); },
	    [](long double *q) { return 1.0L / sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); }, 2);
	normf_rows("__nv_rnorm4df", 4, [](float *v) { return __nv_rnorm4df(v[0], v[1], v[2], v[3]); },
	    [](long double *q) { return 1.0L / sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); }, 2);
	normf_rows("__nv_normf (n = 4)", 4, [](float *v) { return __nv_normf(4, v); },
	    [](long double *q) { return sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); }, 3);
	normf_rows("__nv_rnormf (n = 3)", 3, [](float *v) { return __nv_rnormf(3, v); },
	    [](long double *q) { return 1.0L / sqrtl(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]); }, 2);
	{
		/* sincosf and sincospif agree with the separate functions bit for bit */
		Rng rng(0x1b5a3ULL);
		int bad = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			float x = (float)((rng.unit() - 0.5L) * 200.0L), s, c, sp, cp;
			__nv_sincosf(x, &s, &c);
			__nv_sincospif(x, &sp, &cp);
			bad += !same_value(s, __nv_sinf(x)) || !same_value(c, __nv_cosf(x));
			bad += !same_value(sp, __nv_sinpif(x)) || !same_value(cp, __nv_cospif(x));
		}
		row_exact("__nv_sincosf, __nv_sincospif", bad);
	}
}
