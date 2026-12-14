/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp32/fast.inc - the approximate single precision functions, the __fast_*
 * entries behind __expf, __exp10f, __logf, __log2f, __log10f, __sinf, __cosf,
 * __tanf, __powf and __fdividef (Track #2433, S4b).  Each is a short
 * composition of the PTX approximate instructions, as the CUDA Math API
 * describes them: exp(x) = ex2.approx(x log2 e); exp10 likewise with log2 10;
 * log(x) = lg2.approx(x) ln 2 (and log10 with log10 2); tan = sin.approx /
 * cos.approx through rcp.approx; pow(x, y) = ex2.approx(y lg2.approx(x));
 * fdividef = div.approx.  Bounds (Math API): __expf 2 + floor(|1.173 x|) ulp,
 * __exp10f 2 + floor(|2.97 x|), __logf 2^-21.41 absolute on [0.5, 2] else 3
 * ulp, __log2f 2^-22 absolute on [0.5, 2] else 2 ulp, __log10f 2^-24 absolute
 * on [0.5, 2] else 3 ulp, __sinf and __cosf 2^-21.41 absolute on [-pi, pi],
 * __fdividef 2 ulp for |y| in [2^-126, 2^126].
 */

/* log2(e), log2(10), ln 2 and log10(2) as floats. */
static const float CN_LOG2E_F = 1.44269504088896340736f;
static const float CN_LOG2_10_F = 3.32192809488736234787f;
static const float CN_LN2_F = 0.693147180559945309417f;
static const float CN_LOG10_2_F = 0.301029995663981195214f;

CN_FN float __nv_fast_expf(float a) { return __nvvm_ex2_approx_f(a * CN_LOG2E_F); }
CN_FN float __nv_fast_exp10f(float a) { return __nvvm_ex2_approx_f(a * CN_LOG2_10_F); }
CN_FN float __nv_fast_log2f(float a) { return __nvvm_lg2_approx_f(a); }
CN_FN float __nv_fast_logf(float a) { return __nvvm_lg2_approx_f(a) * CN_LN2_F; }
CN_FN float __nv_fast_log10f(float a) { return __nvvm_lg2_approx_f(a) * CN_LOG10_2_F; }
CN_FN float __nv_fast_sinf(float a) { return __nvvm_sin_approx_f(a); }
CN_FN float __nv_fast_cosf(float a) { return __nvvm_cos_approx_f(a); }
CN_FN float __nv_fast_tanf(float a) { return __nvvm_sin_approx_f(a) * __nvvm_rcp_approx_ftz_f(__nvvm_cos_approx_f(a)); }
CN_FN void __nv_fast_sincosf(float a, float *sp, float *cp)
{
	*sp = __nvvm_sin_approx_f(a);
	*cp = __nvvm_cos_approx_f(a);
}
/* pow(x, 0) and pow(1, y) are 1 for every x and y, which the composition 0 * (-inf)
 * and inf * 0 would turn into NaN; so are the infinite exponents (pow(-1, inf) = 1,
 * 0 or inf by |x| otherwise) and the zero bases (a zero or infinity with the sign of
 * an odd exponent), which the composition cannot express.  A negative base has a
 * real power only for an integral exponent (the sign is that of an odd exponent):
 * lg2.approx of a negative number is NaN, so the magnitude is taken and the sign
 * applied. */
enum { CN_FLOAT_ODD_LIMIT = 1 << 24 };		/* below 2^24 a float integer can be odd */
CN_INL bool cn_float_is_odd_integer(float b)
{
	return __builtin_fabsf(b) < (float)CN_FLOAT_ODD_LIMIT && __builtin_truncf(b) == b && __builtin_truncf(b * 0.5f) != b * 0.5f;
}
CN_FN float __nv_fast_powf(float a, float b)
{
	if (b == 0.0f || a == 1.0f)
		return 1.0f;
	if (a != a || b != b)
		return __builtin_nanf("");
	float mag = __builtin_fabsf(a);
	if (__builtin_isinf(b)) {
		if (mag == 1.0f)
			return 1.0f;
		return ((mag < 1.0f) == (b > 0.0f)) ? 0.0f : __builtin_inff();
	}
	bool odd = cn_float_is_odd_integer(b);
	if (a == 0.0f) {
		float r = b > 0.0f ? 0.0f : __builtin_inff();
		return odd ? __builtin_copysignf(r, a) : r;
	}
	if (a < 0.0f && __builtin_truncf(b) != b)
		return __builtin_nanf("");
	float r = __nvvm_ex2_approx_f(b * __nvvm_lg2_approx_f(mag));
	return (a < 0.0f && odd) ? -r : r;
}
CN_FN float __nv_fast_fdividef(float a, float b) { return __nvvm_div_approx_f(a, b); }
