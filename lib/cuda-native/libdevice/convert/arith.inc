/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * convert/arith.inc - the IEEE operations with an explicit rounding mode
 * (Track #2433, S4b): add, sub, mul, div, reciprocal, square root, fma, in
 * float and double, rn/rz/rd/ru.  Each is one PTX instruction
 * (add.rn.f32, mul.rz.f64, div.rm.f32, rcp.rp.f64, sqrt.rn.f32, fma.rd.f64,
 * and the others of the PTX ISA floating-point instruction chapter), reached
 * through the compiler builtin of that instruction.  The results are exact to
 * the mode, so the suite compares them bit for bit with a quad precision
 * reference rounded in the same direction.  A subtraction is the addition of
 * the negated operand.
 */

#define CN_F_ADD(API, NV) CN_FN float __nv_fadd_##API(float a, float b) { return __nvvm_add_##NV##_f(a, b); }
#define CN_F_SUB(API, NV) CN_FN float __nv_fsub_##API(float a, float b) { return __nvvm_add_##NV##_f(a, -b); }
#define CN_F_MUL(API, NV) CN_FN float __nv_fmul_##API(float a, float b) { return __nvvm_mul_##NV##_f(a, b); }
#define CN_F_DIV(API, NV) CN_FN float __nv_fdiv_##API(float a, float b) { return __nvvm_div_##NV##_f(a, b); }
#define CN_F_RCP(API, NV) CN_FN float __nv_frcp_##API(float a) { return __nvvm_rcp_##NV##_f(a); }
#define CN_F_SQRT(API, NV) CN_FN float __nv_fsqrt_##API(float a) { return __nvvm_sqrt_##NV##_f(a); }
#define CN_F_FMA(API, NV) CN_FN float __nv_fmaf_##API(float a, float b, float c) { return __nvvm_fma_##NV##_f(a, b, c); }
/* The "ieee" forms differ from the plain ones only under flush-to-zero, which
 * this library does not apply. */
#define CN_F_FMA_IEEE(API, NV) CN_FN float __nv_fmaf_ieee_##API(float a, float b, float c) { return __nvvm_fma_##NV##_f(a, b, c); }
#define CN_D_ADD(API, NV) CN_FN double __nv_dadd_##API(double a, double b) { return __nvvm_add_##NV##_d(a, b); }
#define CN_D_SUB(API, NV) CN_FN double __nv_dsub_##API(double a, double b) { return __nvvm_add_##NV##_d(a, -b); }
#define CN_D_MUL(API, NV) CN_FN double __nv_dmul_##API(double a, double b) { return __nvvm_mul_##NV##_d(a, b); }
#define CN_D_DIV(API, NV) CN_FN double __nv_ddiv_##API(double a, double b) { return __nvvm_div_##NV##_d(a, b); }
#define CN_D_RCP(API, NV) CN_FN double __nv_drcp_##API(double a) { return __nvvm_rcp_##NV##_d(a); }
#define CN_D_SQRT(API, NV) CN_FN double __nv_dsqrt_##API(double a) { return __nvvm_sqrt_##NV##_d(a); }
#define CN_D_FMA(API, NV) CN_FN double __nv_fma_##API(double a, double b, double c) { return __nvvm_fma_##NV##_d(a, b, c); }

CN_ROUNDINGS(CN_F_ADD) CN_ROUNDINGS(CN_F_SUB) CN_ROUNDINGS(CN_F_MUL) CN_ROUNDINGS(CN_F_DIV)
CN_ROUNDINGS(CN_F_RCP) CN_ROUNDINGS(CN_F_SQRT) CN_ROUNDINGS(CN_F_FMA) CN_ROUNDINGS(CN_F_FMA_IEEE)
CN_ROUNDINGS(CN_D_ADD) CN_ROUNDINGS(CN_D_SUB) CN_ROUNDINGS(CN_D_MUL) CN_ROUNDINGS(CN_D_DIV)
CN_ROUNDINGS(CN_D_RCP) CN_ROUNDINGS(CN_D_SQRT) CN_ROUNDINGS(CN_D_FMA)

/* The sign of a*t*t - 1, exactly enough to decide a rounding: t*t and a*(t*t)
 * are formed as error-free sums (fma), so the answer is right unless the
 * residual is below 2^-100 of one, which a 24-bit a and a 25-bit t cannot
 * produce short of equality. */
CN_INL int cn_rsqrt_residual_sign(double a, double t)
{
	double t2 = t * t, t2e = __builtin_fma(t, t, -t2);
	double z = a * t2, ze = __builtin_fma(a, t2, -z);
	double r = (z - 1.0) + (ze + a * t2e);
	return r > 0 ? 1 : r < 0 ? -1 : 0;
}

/* 1/sqrt(a), correctly rounded to nearest even (the API's __frsqrt_rn).
 * The double quotient is within two units of its last place; the float it
 * rounds to is then tested against the two midpoints either side with the
 * exact residual above, so a result near a midpoint is decided correctly. */
CN_FN float __nv_frsqrt_rn(float a)
{
	if (a != a || a < 0.0f)
		return __builtin_nanf("");
	if (a == 0.0f)
		return __builtin_copysignf(__builtin_inff(), a);
	if (__builtin_isinf(a))
		return 0.0f;
	double v = (double)a;
	float y = (float)__nvvm_rcp_rn_d(__nvvm_sqrt_rn_d(v));
	cn_u32 bits;
	__builtin_memcpy(&bits, &y, sizeof bits);
	cn_u32 upb = bits + 1, dnb = bits - 1;
	float up, dn;
	__builtin_memcpy(&up, &upb, sizeof up);
	__builtin_memcpy(&dn, &dnb, sizeof dn);
	if (cn_rsqrt_residual_sign(v, ((double)y + (double)up) * 0.5) < 0)
		return up;
	if (cn_rsqrt_residual_sign(v, ((double)y + (double)dn) * 0.5) > 0)
		return dn;
	return y;
}
