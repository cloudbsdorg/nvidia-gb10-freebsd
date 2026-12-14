/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_fast.inc - the approximate single precision functions at the bounds of
 * the CUDA Math API (Programming Guide, Intrinsic Functions): __expf
 * 2 + floor(|1.173 x|) ulp, __exp10f 2 + floor(|2.97 x|), __logf absolute
 * 2^-21.41 on [0.5, 2] else 3 ulp, __log2f absolute 2^-22 on [0.5, 2] else
 * 2 ulp, __log10f absolute 2^-24 on [0.5, 2] else 3 ulp, __sinf and __cosf
 * absolute 2^-21.41 on [-pi, pi], __fdividef 2 ulp for |y| in [2^-126, 2^126].
 * The host build models each PTX approximation inside its documented error
 * (cuda_native_host_math.h); the device row of the test boot measures the
 * hardware.  __tanf and __powf have no stated bound: they are held to the
 * bound that follows from the composition (derived below).
 */

#include "libdevice/rows.h"

static void run_fast()
{
	using namespace ld;
	ULPVAR1(float, __nv_fast_expf, expl(x), -103.0L, 88.7L, CLASS_NORMAL | CLASS_ZERO | CLASS_NAN, 2.0 + std::floor(std::fabs(1.173 * x)))
	ULPVAR1(float, __nv_fast_exp10f, powl(10.0L, x), -37.0L, 38.5L, CLASS_NORMAL | CLASS_ZERO | CLASS_NAN, 2.0 + std::floor(std::fabs(2.97 * x)))
	ULP1_NAMED(float, "__nv_fast_log2f (below 0.5)", __nv_fast_log2f, log2l(x), 1.0e-37L, 0.4999L, CLASS_NORMAL, 2)
	ULP1_NAMED(float, "__nv_fast_log2f (above 2)", __nv_fast_log2f, log2l(x), 2.0001L, 3.0e38L, CLASS_NORMAL, 2)
	ULP1_NAMED(float, "__nv_fast_logf (below 0.5)", __nv_fast_logf, logl(x), 1.0e-37L, 0.4999L, CLASS_NORMAL, 3)
	ULP1_NAMED(float, "__nv_fast_logf (above 2)", __nv_fast_logf, logl(x), 2.0001L, 3.0e38L, CLASS_NORMAL, 3)
	ULP1_NAMED(float, "__nv_fast_log10f (below 0.5)", __nv_fast_log10f, log10l(x), 1.0e-37L, 0.4999L, CLASS_NORMAL, 3)
	ULP1_NAMED(float, "__nv_fast_log10f (above 2)", __nv_fast_log10f, log10l(x), 2.0001L, 3.0e38L, CLASS_NORMAL, 3)
	ABSVAR1(float, "__nv_fast_log2f ([0.5, 2])", __nv_fast_log2f, log2l(x), 0.5L, 2.0L, CLASS_NORMAL, 0x1p-22)
	ABSVAR1(float, "__nv_fast_logf ([0.5, 2])", __nv_fast_logf, logl(x), 0.5L, 2.0L, CLASS_NORMAL, std::exp2(-21.41))
	ABSVAR1(float, "__nv_fast_log10f ([0.5, 2])", __nv_fast_log10f, log10l(x), 0.5L, 2.0L, CLASS_NORMAL, 0x1p-24)
	ABSVAR1(float, "__nv_fast_sinf", __nv_fast_sinf, sinl(x), -3.14159265L, 3.14159265L, CLASS_NORMAL | CLASS_ZERO, std::exp2(-21.41))
	ABSVAR1(float, "__nv_fast_cosf", __nv_fast_cosf, cosl(x), -3.14159265L, 3.14159265L, CLASS_NORMAL | CLASS_ZERO, std::exp2(-21.41))
	/* tan = sin * rcp(cos): the error of the product of the two approximations
	 * (derived: 2^-21 (1 + |tan|)^2 + 4 ulp of the result), away from the poles */
	ABSVAR1(float, "__nv_fast_tanf (derived bound)", __nv_fast_tanf, tanl(x), -1.2L, 1.2L, CLASS_NORMAL,
	    std::exp2(-21.0) * (1.0 + std::fabs(std::tan(x))) * (1.0 + std::fabs(std::tan(x))) + 4 * 0x1p-23 * std::fabs(std::tan(x)))
	{
		/* powf: ex2 (2 ulp) of y * lg2(x), where lg2 is off by 2^-22 absolute and the
		 * product rounds: 2 + 3 |y| + |y lg2 x| ulp, for results in the normal range */
		Rng rng(0x91ULL);
		int bad = 0;
		double worst = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			float x = (float)(0.01L + rng.unit() * 20.0L), y = (float)((rng.unit() - 0.5L) * 20.0L);
			double t = (double)y * std::log2((double)x);
			if (std::fabs(t) > 120)
				continue;
			double e = ulp_error<float>(__nv_fast_powf(x, y), powl((long double)x, (long double)y));
			double b = 2.0 + 3.0 * std::fabs(y) + std::fabs(t);
			if (e > b)
				bad++;
			worst = (e / b > worst ? e / b : worst);
		}
		row_ratio("__nv_fast_powf (derived bound)", worst, bad == 0);
		/* the special values the composition would turn into NaN */
		int sb = !(__nv_fast_powf(0.0f, 0.0f) == 1.0f && __nv_fast_powf(1.0f, INFINITY) == 1.0f &&
		    __nv_fast_powf(NAN, 0.0f) == 1.0f && __nv_fast_powf(1.0f, NAN) == 1.0f && __nv_fast_powf(-0.0f, 0.0f) == 1.0f);
		row_exact("__nv_fast_powf (pow(x, 0) and pow(1, y))", sb);
		/* a negative base: real only for an integral exponent, the sign that of an odd one */
		int nb = !(std::isnan(__nv_fast_powf(-2.0f, 0.5f)) && std::isnan(__nv_fast_powf(-2.0f, -1.5f)));
		for (int e = -6; e <= 7; e++) {
			float want = std::pow(-1.7f, (float)e), got = __nv_fast_powf(-1.7f, (float)e);
			nb += !(std::signbit(got) == std::signbit(want) && ulp_error<float>(got, (long double)want) <= 2.0 + 3.0 * std::fabs(e) + std::fabs(e * std::log2(1.7)));
		}
		nb += !(std::signbit(__nv_fast_powf(-2.0f, 3.0f)) && !std::signbit(__nv_fast_powf(-2.0f, 2.0f)) &&
		    !std::signbit(__nv_fast_powf(-2.0f, 16777216.0f)));
		row_exact("__nv_fast_powf (negative bases)", nb);
		/* zero bases and infinite exponents: the pow rules, which the composition cannot give */
		const float zs[] = {0.0f, -0.0f};
		const float es[] = {-3.0f, -2.0f, 2.0f, 3.0f, 0.5f, -0.5f, INFINITY, -INFINITY, 1.0e10f};
		const float bs[] = {-1.0f, 1.0f, -2.0f, 2.0f, -0.5f, 0.5f, -0.0f, 0.0f, INFINITY, -INFINITY};
		int zb = 0;
		for (float z : zs)
			for (float e : es)
				zb += !same_value(__nv_fast_powf(z, e), std::pow(z, e));
		for (float a : bs)
		{
			zb += !same_value(__nv_fast_powf(a, INFINITY), std::pow(a, INFINITY));
			zb += !same_value(__nv_fast_powf(a, -INFINITY), std::pow(a, -INFINITY));
		}
		zb += !(std::isnan(__nv_fast_powf(NAN, 1.0f)) && std::isnan(__nv_fast_powf(2.0f, NAN)) && __nv_fast_powf(-1.0f, INFINITY) == 1.0f);
		row_exact("__nv_fast_powf (zero bases, infinite exponents)", zb);
	}
	{
		int bad = 0;
		Rng rng(0x92ULL);
		float s, c;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			float x = (float)((rng.unit() - 0.5L) * 6.0L);
			__nv_fast_sincosf(x, &s, &c);
			bad += !same_value(s, __nv_fast_sinf(x)) || !same_value(c, __nv_fast_cosf(x));
		}
		row_exact("__nv_fast_sincosf", bad);
	}
	{
		/* fdividef: 2 ulp for |y| in [2^-126, 2^126]; zero above (NaN for an infinite numerator) */
		Rng rng(0x93ULL);
		Worst w;
		int bad = 0;
		for (int i = 0; i < SAMPLES_PER_CASE; i++) {
			float x = (float)((rng.unit() - 0.5L) * 2000.0L * powl(2.0L, (int)(rng.next() % 60) - 30));
			float y = (float)((rng.unit() + 0.01L) * powl(2.0L, (int)(rng.next() % 250) - 125));
			if (i & 1)
				y = -y;
			w.note(ulp_error<float>(__nv_fast_fdividef(x, y), (long double)x / (long double)y), x, y);
		}
		row_worst("__nv_fast_fdividef", w, 2);
		bad += !(__nv_fast_fdividef(1.0f, 0x1.8p127f) == 0.0f && std::isnan(__nv_fast_fdividef(INFINITY, 0x1.8p127f)) &&
		    std::isnan(__nv_fast_fdividef(NAN, 1.0f)) && __nv_fast_fdividef(1.0f, 0.0f) == INFINITY);
		bad += !(std::isnan(__nv_fast_fdividef(NAN, 0x1.8p127f)) && std::isnan(__nv_fast_fdividef(0x1.8p127f, NAN)));
		row_exact("__nv_fast_fdividef (|y| > 2^126, special values)", bad);
		/* the reciprocal instruction flushes subnormals, in and out */
		int fb = !(__nvvm_rcp_approx_ftz_f(FLT_MAX) == 0.0f && std::isinf(__nvvm_rcp_approx_ftz_f(1.0e-39f)) &&
		    std::signbit(__nvvm_rcp_approx_ftz_f(-FLT_MAX)));
		row_exact("host model: rcp.approx.ftz flushes subnormals", fb);
	}
}
