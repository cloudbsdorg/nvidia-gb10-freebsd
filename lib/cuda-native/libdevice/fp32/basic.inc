/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp32/basic.inc - the exact functions of the float library (Track #2433,
 * S4b): the single precision forms of fp64/basic.inc.  A float is converted
 * to double, which is exact, the double function is evaluated, and the
 * result, which is exactly a float, is converted back: fmodf, remainderf,
 * remquof and the rounding functions need no separate algorithm, and the
 * special values are the double ones.  saturatef clamps to [0, 1].
 */

CN_FN float __nv_fabsf(float a) { return __builtin_fabsf(a); }
CN_FN float __nv_copysignf(float a, float b) { return __builtin_copysignf(a, b); }
CN_FN float __nv_fmaxf(float a, float b) { return __builtin_fmaxf(a, b); }
CN_FN float __nv_fminf(float a, float b) { return __builtin_fminf(a, b); }
CN_FN float __nv_fdimf(float a, float b)
{
	if (a != a || b != b)
		return __builtin_nanf("");
	return a > b ? a - b : 0.0f;
}
CN_FN float __nv_fmaf(float a, float b, float c) { return __builtin_fmaf(a, b, c); }
CN_FN float __nv_ceilf(float a) { return __builtin_ceilf(a); }
CN_FN float __nv_floorf(float a) { return __builtin_floorf(a); }
CN_FN float __nv_truncf(float a) { return __builtin_truncf(a); }
CN_FN float __nv_rintf(float a) { return __builtin_rintf(a); }
CN_FN float __nv_nearbyintf(float a) { return __builtin_rintf(a); }
CN_FN float __nv_roundf(float a) { return (float)__nv_round((double)a); }
CN_FN long long __nv_llrintf(float a) { return __nvvm_f2ll_rn(a); }
CN_FN long long __nv_llroundf(float a) { return __nvvm_d2ll_rz(__nv_round((double)a)); }

CN_FN float __nv_fmodf(float a, float b) { return (float)__nv_fmod((double)a, (double)b); }
CN_FN float __nv_remainderf(float a, float b) { return (float)__nv_remainder((double)a, (double)b); }
CN_FN float __nv_remquof(float a, float b, int *quo) { return (float)__nv_remquo((double)a, (double)b, quo); }
CN_FN float __nv_frexpf(float a, int *e) { return (float)__nv_frexp((double)a, e); }
CN_FN float __nv_scalbnf(float a, int n) { return (float)cn_scalbn((double)a, n); }
CN_FN float __nv_ldexpf(float a, int n) { return (float)cn_scalbn((double)a, n); }
CN_FN float __nv_modff(float a, float *ip)
{
	double ipd;
	float r = (float)__nv_modf((double)a, &ipd);
	*ip = (float)ipd;
	return r;
}
CN_FN int __nv_ilogbf(float a)
{
	if (a != a || a == 0.0f)
		return CN_ILOGB_ZERO_NAN;
	return __builtin_isinf(a) ? CN_ILOGB_INF : __nv_ilogb((double)a);
}
CN_FN float __nv_logbf(float a) { return (float)__nv_logb((double)a); }
CN_FN float __nv_nextafterf(float a, float b)
{
	if (a != a || b != b)
		return __builtin_nanf("");
	if (a == b)
		return b;
	if (a == 0.0f)
		return __builtin_copysignf(__builtin_bit_cast(float, 1u), b);
	cn_u32 bits = __builtin_bit_cast(cn_u32, a);
	bool away = (a < b) == (a > 0.0f);
	return __builtin_bit_cast(float, away ? bits + 1 : bits - 1);
}
CN_FN float __nv_nanf(const signed char *tag) { (void)tag; return __builtin_nanf(""); }
CN_FN float __nv_saturatef(float a) { return a != a || a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a); }

CN_FN int __nv_isnanf(float a) { return a != a; }
CN_FN int __nv_isinff(float a) { return __builtin_isinf(a); }
CN_FN int __nv_finitef(float a) { return __builtin_isfinite(a); }
CN_FN int __nv_signbitf(float a) { return __builtin_signbitf(a) != 0; }
