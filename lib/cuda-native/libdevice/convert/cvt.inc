/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * convert/cvt.inc - conversions between float, double and the integer types
 * with an explicit rounding mode, and between float and half (Track #2433,
 * S4b).  The rounded forms are the PTX cvt instruction of the same name
 * (cvt.rz.s32.f64, cvt.rp.f32.s64, ...), through the compiler builtins: a
 * conversion to an integer saturates and turns NaN into 0, as PTX defines.
 * The half forms are plain integer arithmetic on the binary16 format.
 */

#define CN_D2F(API, NV) CN_FN float __nv_double2float_##API(double a) { return __nvvm_d2f_##NV(a); }
#define CN_D2I(API, NV) CN_FN int __nv_double2int_##API(double a) { return __nvvm_d2i_##NV(a); }
#define CN_D2UI(API, NV) CN_FN unsigned int __nv_double2uint_##API(double a) { return __nvvm_d2ui_##NV(a); }
#define CN_D2LL(API, NV) CN_FN long long __nv_double2ll_##API(double a) { return __nvvm_d2ll_##NV(a); }
#define CN_D2ULL(API, NV) CN_FN unsigned long long __nv_double2ull_##API(double a) { return __nvvm_d2ull_##NV(a); }
#define CN_F2I(API, NV) CN_FN int __nv_float2int_##API(float a) { return __nvvm_f2i_##NV(a); }
#define CN_F2UI(API, NV) CN_FN unsigned int __nv_float2uint_##API(float a) { return __nvvm_f2ui_##NV(a); }
#define CN_F2LL(API, NV) CN_FN long long __nv_float2ll_##API(float a) { return __nvvm_f2ll_##NV(a); }
#define CN_F2ULL(API, NV) CN_FN unsigned long long __nv_float2ull_##API(float a) { return __nvvm_f2ull_##NV(a); }
#define CN_I2F(API, NV) CN_FN float __nv_int2float_##API(int a) { return __nvvm_i2f_##NV(a); }
#define CN_UI2F(API, NV) CN_FN float __nv_uint2float_##API(unsigned int a) { return __nvvm_ui2f_##NV(a); }
#define CN_LL2F(API, NV) CN_FN float __nv_ll2float_##API(long long a) { return __nvvm_ll2f_##NV(a); }
#define CN_ULL2F(API, NV) CN_FN float __nv_ull2float_##API(unsigned long long a) { return __nvvm_ull2f_##NV(a); }
#define CN_LL2D(API, NV) CN_FN double __nv_ll2double_##API(long long a) { return __nvvm_ll2d_##NV(a); }
#define CN_ULL2D(API, NV) CN_FN double __nv_ull2double_##API(unsigned long long a) { return __nvvm_ull2d_##NV(a); }

CN_ROUNDINGS(CN_D2F) CN_ROUNDINGS(CN_D2I) CN_ROUNDINGS(CN_D2UI) CN_ROUNDINGS(CN_D2LL) CN_ROUNDINGS(CN_D2ULL)
CN_ROUNDINGS(CN_F2I) CN_ROUNDINGS(CN_F2UI) CN_ROUNDINGS(CN_F2LL) CN_ROUNDINGS(CN_F2ULL)
CN_ROUNDINGS(CN_I2F) CN_ROUNDINGS(CN_UI2F) CN_ROUNDINGS(CN_LL2F) CN_ROUNDINGS(CN_ULL2F)
CN_ROUNDINGS(CN_LL2D) CN_ROUNDINGS(CN_ULL2D)

/* int and unsigned int to double are exact: one rounding mode, rn. */
CN_FN double __nv_int2double_rn(int a) { return (double)a; }
CN_FN double __nv_uint2double_rn(unsigned int a) { return (double)a; }

/* IEEE binary16: 1 sign, 5 exponent (bias 15), 10 fraction bits. */
enum {
	CN_HALF_FRAC_BITS = 10, CN_HALF_EXP_BITS = 5, CN_HALF_BIAS = 15,
	CN_HALF_EXP_MASK = (1 << CN_HALF_EXP_BITS) - 1, CN_HALF_SIGN_SHIFT = 15,
	CN_FLT_FRAC_BITS = 23, CN_FLT_BIAS = 127, CN_FLT_EXP_MASK = 0xff, CN_FLT_SIGN_SHIFT = 31,
	CN_HALF_FRAC_MASK = (1 << CN_HALF_FRAC_BITS) - 1
};

CN_FN float __nv_half2float(unsigned short h)
{
	cn_u32 sign = (cn_u32)(h >> CN_HALF_SIGN_SHIFT) << CN_FLT_SIGN_SHIFT;
	cn_u32 exp = (h >> CN_HALF_FRAC_BITS) & CN_HALF_EXP_MASK;
	cn_u32 frac = h & CN_HALF_FRAC_MASK;
	cn_u32 bits;
	if (exp == CN_HALF_EXP_MASK) {		/* infinity or NaN: the payload moves up */
		bits = sign | ((cn_u32)CN_FLT_EXP_MASK << CN_FLT_FRAC_BITS) | (frac << (CN_FLT_FRAC_BITS - CN_HALF_FRAC_BITS));
	} else if (exp == 0 && frac == 0) {
		bits = sign;
	} else if (exp == 0) {			/* subnormal half: normal in float */
		int shift = __builtin_clz(frac) - (32 - CN_HALF_FRAC_BITS - 1);	/* to bit 10 */
		frac = (frac << shift) & CN_HALF_FRAC_MASK;
		bits = sign | ((cn_u32)(CN_FLT_BIAS - CN_HALF_BIAS + 1 - shift) << CN_FLT_FRAC_BITS) |
		    (frac << (CN_FLT_FRAC_BITS - CN_HALF_FRAC_BITS));
	} else {
		bits = sign | ((cn_u32)(exp + CN_FLT_BIAS - CN_HALF_BIAS) << CN_FLT_FRAC_BITS) |
		    (frac << (CN_FLT_FRAC_BITS - CN_HALF_FRAC_BITS));
	}
	float f;
	__builtin_memcpy(&f, &bits, sizeof f);
	return f;
}

/* float to binary16 rounded to nearest even; overflow gives infinity, NaN
 * stays NaN (quiet), results below the half subnormals round to zero. */
CN_FN unsigned short __nv_float2half_rn(float a)
{
	cn_u32 bits;
	__builtin_memcpy(&bits, &a, sizeof bits);
	cn_u32 sign = (bits >> CN_FLT_SIGN_SHIFT) << CN_HALF_SIGN_SHIFT;
	cn_u32 mag = bits & 0x7fffffffu;
	int exp = (int)(mag >> CN_FLT_FRAC_BITS) - CN_FLT_BIAS + CN_HALF_BIAS;	/* half exponent field */
	cn_u32 frac = mag & ((1u << CN_FLT_FRAC_BITS) - 1);
	enum { DROP = CN_FLT_FRAC_BITS - CN_HALF_FRAC_BITS, QUIET_BIT = 1 << (CN_HALF_FRAC_BITS - 1) };
	if ((mag >> CN_FLT_FRAC_BITS) == CN_FLT_EXP_MASK)	/* inf or NaN */
		return (unsigned short)(sign | (CN_HALF_EXP_MASK << CN_HALF_FRAC_BITS) | (frac ? (QUIET_BIT | (frac >> DROP)) : 0));
	if (exp >= CN_HALF_EXP_MASK)				/* too large */
		return (unsigned short)(sign | (CN_HALF_EXP_MASK << CN_HALF_FRAC_BITS));
	if (exp < -CN_HALF_FRAC_BITS)				/* below half of the least subnormal */
		return (unsigned short)sign;
	/* q is the kept part, rem the dropped bits, shift how many were dropped.
	 * Normal half: the fraction loses DROP bits.  Subnormal half: the
	 * fraction with its implicit one loses DROP + 1 - exp bits. */
	cn_u32 m = exp <= 0 ? (frac | (1u << CN_FLT_FRAC_BITS)) : frac;
	cn_u32 shift = exp <= 0 ? (cn_u32)(DROP + 1 - exp) : (cn_u32)DROP;
	cn_u32 q = m >> shift;
	cn_u32 rem = m & ((1u << shift) - 1);
	cn_u32 half = 1u << (shift - 1);
	if (rem > half || (rem == half && (q & 1)))
		q++;
	/* for a normal half the exponent field joins q, so a carry out of the
	 * fraction increments the exponent (and 0x7c00 is infinity) */
	cn_u32 out = exp <= 0 ? q : ((cn_u32)exp << CN_HALF_FRAC_BITS) + q;
	return (unsigned short)(sign | out);
}
