// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// fp8_test.cu - cuda-native SDK test input (Track #2433): cuda_fp8.h, the
// two 8-bit floating-point formats of the CUDA Math API.
//
// Host side (clang -x cuda --cuda-host-only, linked and run): main() checks
// the host path against a reference built here, apart from the header:
//   - the decode of every one of the 256 codes of each format, from the
//     definition of the format (sign, exponent field, mantissa field);
//   - the encode of every half and every bfloat16 value, and of a sweep of
//     binary32 values, against a brute-force nearest-code search over the
//     decoded table (ties to the even code), with the overflow rule of each
//     saturation mode;
//   - the round trip of every code, the ties and the neighbours of every
//     pair of adjacent codes, NaN, infinity, saturation, subnormals, zero
//     signs, the x2 and x4 lane order and the class conversions ggml uses.
// It prints one "ok" or "FAIL" line per check and returns the failures.
//
// Device side (clang -x cuda --cuda-device-only -S): one kernel per form,
// each preceded by a line
//
//	// isa: KERNEL|REGEX
//
// which names the PTX instruction the kernel must lower to, and "// isa-no:"
// for an instruction it must not contain.

#include <math.h>
#include <stdio.h>

#include <cuda_fp8.h>
#include <vector_functions.h>

/* ---- layout: checked on both sides -------------------------------------- */
static_assert(sizeof(__nv_fp8_e4m3) == 1 && alignof(__nv_fp8_e4m3) == 1,
    "__nv_fp8_e4m3 is one byte");
static_assert(sizeof(__nv_fp8_e5m2) == 1 && alignof(__nv_fp8_e5m2) == 1,
    "__nv_fp8_e5m2 is one byte");
static_assert(sizeof(__nv_fp8x2_e4m3) == 2 && alignof(__nv_fp8x2_e4m3) == 2,
    "__nv_fp8x2_e4m3 is 2 bytes aligned to 2");
static_assert(sizeof(__nv_fp8x2_e5m2) == 2 && alignof(__nv_fp8x2_e5m2) == 2,
    "__nv_fp8x2_e5m2 is 2 bytes aligned to 2");
static_assert(sizeof(__nv_fp8x4_e4m3) == 4 && alignof(__nv_fp8x4_e4m3) == 4,
    "__nv_fp8x4_e4m3 is 4 bytes aligned to 4");
static_assert(sizeof(__nv_fp8x4_e5m2) == 4 && alignof(__nv_fp8x4_e5m2) == 4,
    "__nv_fp8x4_e5m2 is 4 bytes aligned to 4");
static_assert(__is_trivially_copyable(__nv_fp8_e4m3) &&
    __is_trivially_copyable(__nv_fp8x2_e4m3) &&
    __is_trivially_copyable(__nv_fp8x4_e5m2),
    "the types are usable in __shared__ arrays and as kernel parameters");
static_assert(__is_trivially_constructible(__nv_fp8_e4m3) &&
    __is_trivially_constructible(__nv_fp8x4_e5m2),
    "a default-constructed value is uninitialised, not ill-formed");
static_assert(sizeof(__nv_fp8_storage_t) == 1 &&
    sizeof(__nv_fp8x2_storage_t) == 2 && sizeof(__nv_fp8x4_storage_t) == 4,
    "the storage types are 1, 2 and 4 bytes");

/* ---- device side: one kernel per form ----------------------------------- */
#if defined(__CUDA_ARCH__)

// isa: k_f32_to_e4m3|cvt\.rn\.satfinite\.e4m3x2\.f32
extern "C" __global__ void k_f32_to_e4m3(const float *in, unsigned char *out)
{
	out[0] = __nv_cvt_float_to_fp8(in[0], __NV_SATFINITE, __NV_E4M3);
}

// isa: k_f32_to_e5m2|cvt\.rn\.satfinite\.e5m2x2\.f32
extern "C" __global__ void k_f32_to_e5m2(const float *in, unsigned char *out)
{
	out[0] = __nv_cvt_float_to_fp8(in[0], __NV_SATFINITE, __NV_E5M2);
}

// isa: k_ctor_e4m3|cvt\.rn\.satfinite\.e4m3x2\.f32
extern "C" __global__ void k_ctor_e4m3(const float *in, __nv_fp8_e4m3 *out)
{
	out[0] = __nv_fp8_e4m3(in[0]);
}

// isa: k_e4m3_to_half2|cvt\.rn\.f16x2\.e4m3x2
extern "C" __global__ void k_e4m3_to_half2(const __nv_fp8x2_e4m3 *in,
    __half2 *out)
{
	out[0] = __half2(in[0]);
}

// isa: k_e5m2_to_float2|cvt\.rn\.f16x2\.e5m2x2
extern "C" __global__ void k_e5m2_to_float2(const __nv_fp8x2_e5m2 *in,
    float2 *out)
{
	out[0] = float2(in[0]);
}

// isa: k_half2_to_e5m2|cvt\.rn\.satfinite\.e5m2x2\.f16x2
extern "C" __global__ void k_half2_to_e5m2(const __half2 *in,
    __nv_fp8x2_e5m2 *out)
{
	out[0] = __nv_fp8x2_e5m2(in[0]);
}

// isa: k_float2_to_e4m3x2|cvt\.rn\.satfinite\.e4m3x2\.f32
extern "C" __global__ void k_float2_to_e4m3x2(const float2 *in,
    __nv_fp8x2_e4m3 *out)
{
	out[0] = __nv_fp8x2_e4m3(in[0]);
}

// isa: k_float4_to_e4m3x4|cvt\.rn\.satfinite\.e4m3x2\.f32
extern "C" __global__ void k_float4_to_e4m3x4(const float4 *in,
    __nv_fp8x4_e4m3 *out)
{
	out[0] = __nv_fp8x4_e4m3(in[0]);
}

// isa: k_e4m3x4_to_float4|cvt\.rn\.f16x2\.e4m3x2
extern "C" __global__ void k_e4m3x4_to_float4(const __nv_fp8x4_e4m3 *in,
    float4 *out)
{
	out[0] = float4(in[0]);
}

/* No PTX form converts without saturation: __NV_NOSAT is the software path. */
// isa: k_f32_nosat|shr\.
// isa-no: k_f32_nosat|cvt\.rn\.satfinite
extern "C" __global__ void k_f32_nosat(const float *in, unsigned char *out)
{
	out[0] = __nv_cvt_float_to_fp8(in[0], __NV_NOSAT, __NV_E4M3);
}

#else /* host side */

#include "check.h"

/* The formats, written once as data: what the definition of each says. */
enum fmt_kind { FMT_E4M3, FMT_E5M2 };

struct fmt {
	const char *name;
	__nv_fp8_interpretation_t interp;
	int man_bits;		/* mantissa field width */
	int exp_bits;		/* exponent field width */
	int bias;		/* exponent bias */
	bool has_inf;		/* e5m2 keeps IEEE infinities, e4m3 has none */
	int max_code;		/* the largest finite magnitude code */
	int nonfinite_code;	/* NaN (e4m3) or infinity (e5m2) at the top */
	double overflow_at;	/* the magnitude from which the result is not finite */
	bool overflow_inclusive; /* a tie at overflow_at overflows */
};

static const fmt k_e4m3 = { "e4m3", __NV_E4M3, 3, 4, 7, false, 0x7E, 0x7F,
    464.0, false };
static const fmt k_e5m2 = { "e5m2", __NV_E5M2, 2, 5, 15, true, 0x7B, 0x7C,
    61440.0, true };

/* ref_decode: the value of a code, from the definition of the format.  NaN
 * is returned as NAN; the sign of a zero is kept. */
static double ref_decode(const fmt &f, int code)
{
	const int sign = (code >> 7) & 1;
	const int man_mask = (1 << f.man_bits) - 1;
	const int exp_mask = (1 << f.exp_bits) - 1;
	const int e = (code >> f.man_bits) & exp_mask;
	const int m = code & man_mask;
	double v;

	if (f.has_inf && e == exp_mask)
		return m ? NAN : (sign ? -INFINITY : INFINITY);
	if (!f.has_inf && e == exp_mask && m == man_mask)
		return NAN;
	if (e == 0)
		v = ldexp((double)m / (1 << f.man_bits), 1 - f.bias);
	else
		v = ldexp(1.0 + (double)m / (1 << f.man_bits), e - f.bias);
	return sign ? -v : v;
}

/* ref_encode: the code of v by brute force: the nearest finite magnitude, a
 * tie to the even code, then the overflow rule of the saturation mode. */
static int ref_encode(const fmt &f, double v, __nv_saturation_t sat)
{
	int sign = signbit(v) ? 0x80 : 0;
	double a = fabs(v);
	int best = 0;
	double best_err;

	if (isnan(v))
		return f.nonfinite_code | (f.has_inf ? 0x03 : 0);
	if (isinf(a) || a > f.overflow_at ||
	    (f.overflow_inclusive && a == f.overflow_at)) {
		if (sat == __NV_SATFINITE)
			return sign | f.max_code;
		return sign | f.nonfinite_code;
	}
	best_err = fabs(a - ref_decode(f, 0));
	for (int c = 1; c <= f.max_code; c++) {
		const double err = fabs(a - ref_decode(f, c));

		if (err < best_err || (err == best_err && (c & 1) == 0)) {
			best = c;
			best_err = err;
		}
	}
	return sign | best;
}

static bool is_nan_code(const fmt &f, int code)
{
	return isnan(ref_decode(f, code));
}

static unsigned char enc_f(const fmt &f, float x, __nv_saturation_t s)
{
	return __nv_cvt_float_to_fp8(x, s, f.interp);
}

static unsigned char enc_d(const fmt &f, double x, __nv_saturation_t s)
{
	return __nv_cvt_double_to_fp8(x, s, f.interp);
}

/* The binary32 values the encode sweep draws. */
static const int SWEEP_COUNT = 1 << 18;

/* half_raw_of: the raw half of a float the half can hold. */
static __half_raw half_raw_of(float x)
{
	const __half h = __float2half(x);

	return h;
}

static void check_decode(const fmt &f)
{
	char name[96];
	int bad_half = 0, bad_class = 0, bad_zero = 0, bad_float = 0;

	for (int code = 0; code < 256; code++) {
		const double want = ref_decode(f, code);
		const __half_raw h = __nv_cvt_fp8_to_halfraw((__nv_fp8_storage_t)code,
		    f.interp);
		const float hf = __half2float(__half(h));
		__nv_fp8_e4m3 a;
		__nv_fp8_e5m2 b;
		float cf;

		if (f.interp == __NV_E4M3) {
			a.__x = (__nv_fp8_storage_t)code;
			cf = (float)a;
		} else {
			b.__x = (__nv_fp8_storage_t)code;
			cf = (float)b;
		}
		if (isnan(want)) {
			bad_half += !isnan(hf);
			bad_class += !isnan(cf);
		} else {
			bad_half += !(hf == (float)want &&
			    signbit(hf) == signbit(want));
			bad_class += !(cf == (float)want &&
			    signbit(cf) == signbit(want));
		}
		bad_zero += (want == 0.0 && signbit(want) != signbit(cf));
		bad_float += !isnan(want) && ((float)want != cf);
	}
	snprintf(name, sizeof name, "%s: all 256 codes decode to the half the definition gives", f.name);
	truth(name, bad_half == 0);
	snprintf(name, sizeof name, "%s: all 256 codes decode to the float through the class", f.name);
	truth(name, bad_class == 0 && bad_float == 0);
	snprintf(name, sizeof name, "%s: a code converts to bool true unless its magnitude is zero", f.name);
	{
		__nv_fp8_e4m3 e4;
		__nv_fp8_e5m2 e5;
		int bad_bool = 0;

		for (int code = 0; code < 256; code++) {
			const bool want = (code & 0x7F) != 0;

			e4.__x = e5.__x = (__nv_fp8_storage_t)code;
			bad_bool += (f.interp == __NV_E4M3 ? (bool)e4 : (bool)e5) != want;
		}
		truth(name, bad_bool == 0);
	}
	snprintf(name, sizeof name, "%s: the sign of a zero code survives the decode", f.name);
	truth(name, bad_zero == 0);
}

static void check_roundtrip(const fmt &f)
{
	char name[96];
	int bad_f = 0, bad_d = 0, bad_nosat = 0, bad_h = 0;

	for (int code = 0; code < 256; code++) {
		const double v = ref_decode(f, code);
		const int mag = code & 0x7F;

		if (is_nan_code(f, code) || isinf(v))
			continue;
		bad_f += enc_f(f, (float)v, __NV_SATFINITE) != code;
		bad_d += enc_d(f, v, __NV_SATFINITE) != code;
		bad_nosat += enc_f(f, (float)v, __NV_NOSAT) != code;
		if (mag <= f.max_code)
			bad_h += __nv_cvt_halfraw_to_fp8(
			    half_raw_of((float)v), __NV_SATFINITE, f.interp) != code;
	}
	snprintf(name, sizeof name, "%s: every finite code round-trips through float", f.name);
	truth(name, bad_f == 0);
	snprintf(name, sizeof name, "%s: every finite code round-trips through double", f.name);
	truth(name, bad_d == 0);
	snprintf(name, sizeof name, "%s: every finite code round-trips without saturation", f.name);
	truth(name, bad_nosat == 0);
	snprintf(name, sizeof name, "%s: every finite code round-trips through half", f.name);
	truth(name, bad_h == 0);
}

/* xorshift32: a small deterministic generator for the sweep. */
static unsigned int xorshift32(unsigned int *state)
{
	unsigned int x = *state;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return x;
}

static void check_encode_sweeps(const fmt &f)
{
	char name[96];
	int bad_half = 0, bad_bf = 0, bad_flt = 0, bad_flt_nosat = 0;
	unsigned int lcg = 12345u;

	for (unsigned int u = 0; u < 65536u; u++) {
		const __half_raw hr = { (unsigned short)u };
		const __nv_bfloat16_raw br = { (unsigned short)u };
		const float hv = __half2float(__half(hr));
		const float bv = __bfloat162float(__nv_bfloat16(br));

		if (!isnan(hv)) {
			bad_half += __nv_cvt_halfraw_to_fp8(hr, __NV_SATFINITE,
			    f.interp) != ref_encode(f, hv, __NV_SATFINITE);
			bad_half += __nv_cvt_halfraw_to_fp8(hr, __NV_NOSAT,
			    f.interp) != ref_encode(f, hv, __NV_NOSAT);
		}
		if (!isnan(bv)) {
			bad_bf += __nv_cvt_bfloat16raw_to_fp8(br, __NV_SATFINITE,
			    f.interp) != ref_encode(f, bv, __NV_SATFINITE);
			bad_bf += __nv_cvt_bfloat16raw_to_fp8(br, __NV_NOSAT,
			    f.interp) != ref_encode(f, bv, __NV_NOSAT);
		}
	}
	for (int i = 0; i < SWEEP_COUNT; i++) {
		/* A random significand in [1, 2) and an exponent from 2^-22 to
		 * 2^18, so the sweep covers the subnormals, the normals and
		 * the overflow of both formats. */
		const unsigned int r1 = xorshift32(&lcg);
		const unsigned int r2 = xorshift32(&lcg);
		const float frac = (float)(r1 >> 9) / 8388608.0f;
		const int e = (int)(r2 % 41u) - 22;
		float x = ldexpf(1.0f + frac, e);

		if (r2 & 0x80000000u)
			x = -x;
		bad_flt += enc_f(f, x, __NV_SATFINITE) !=
		    ref_encode(f, x, __NV_SATFINITE);
		bad_flt_nosat += enc_f(f, x, __NV_NOSAT) !=
		    ref_encode(f, x, __NV_NOSAT);
	}
	snprintf(name, sizeof name, "%s: all 65536 half values encode as the nearest code", f.name);
	truth(name, bad_half == 0);
	snprintf(name, sizeof name, "%s: all 65536 bfloat16 values encode as the nearest code", f.name);
	truth(name, bad_bf == 0);
	snprintf(name, sizeof name, "%s: %d binary32 values encode as the nearest code (saturating)", f.name, SWEEP_COUNT);
	truth(name, bad_flt == 0);
	snprintf(name, sizeof name, "%s: %d binary32 values encode as the nearest code (not saturating)", f.name, SWEEP_COUNT);
	truth(name, bad_flt_nosat == 0);
}

static void check_ties(const fmt &f)
{
	char name[96];
	int bad_tie = 0, bad_up = 0, bad_down = 0, bad_tie_d = 0;

	for (int c = 0; c < f.max_code; c++) {
		const double lo = ref_decode(f, c);
		const double hi = ref_decode(f, c + 1);
		const float mid = (float)((lo + hi) / 2.0);
		const int even = (c % 2 == 0) ? c : c + 1;

		bad_tie += enc_f(f, mid, __NV_SATFINITE) != even;
		bad_tie += enc_f(f, -mid, __NV_SATFINITE) != (even | 0x80);
		bad_tie_d += enc_d(f, (double)mid, __NV_SATFINITE) != even;
		bad_up += enc_f(f, nextafterf(mid, INFINITY), __NV_SATFINITE) !=
		    c + 1;
		bad_down += enc_f(f, nextafterf(mid, 0.0f), __NV_SATFINITE) != c;
	}
	snprintf(name, sizeof name, "%s: the tie between adjacent codes goes to the even code", f.name);
	truth(name, bad_tie == 0 && bad_tie_d == 0);
	snprintf(name, sizeof name, "%s: one binary32 step above a tie rounds up", f.name);
	truth(name, bad_up == 0);
	snprintf(name, sizeof name, "%s: one binary32 step below a tie rounds down", f.name);
	truth(name, bad_down == 0);
}

static void check_special(const fmt &f)
{
	char name[112];
	const int max = f.max_code;
	const float maxf = (float)ref_decode(f, max);
	const float tie = (float)f.overflow_at;
	const float below = nextafterf(tie, 0.0f);
	const float above = nextafterf(tie, INFINITY);
	const int over_nosat = f.nonfinite_code;

	snprintf(name, sizeof name, "%s: NaN encodes to a NaN code, saturating or not", f.name);
	truth(name, is_nan_code(f, enc_f(f, NAN, __NV_SATFINITE)) &&
	    is_nan_code(f, enc_f(f, NAN, __NV_NOSAT)) &&
	    is_nan_code(f, enc_d(f, NAN, __NV_SATFINITE)));
	snprintf(name, sizeof name, "%s: infinity saturates to the largest finite code", f.name);
	bits(name, enc_f(f, INFINITY, __NV_SATFINITE) |
	    (enc_f(f, -INFINITY, __NV_SATFINITE) << 8),
	    (unsigned)max | ((unsigned)(max | 0x80) << 8));
	snprintf(name, sizeof name, "%s: infinity without saturation is %s", f.name,
	    f.has_inf ? "infinity" : "NaN");
	bits(name, enc_f(f, INFINITY, __NV_NOSAT) |
	    (enc_f(f, -INFINITY, __NV_NOSAT) << 8),
	    (unsigned)over_nosat | ((unsigned)(over_nosat | 0x80) << 8));
	snprintf(name, sizeof name, "%s: a huge value saturates to the largest finite code", f.name);
	bits(name, enc_f(f, 3.0e38f, __NV_SATFINITE) |
	    (enc_d(f, 1.0e300, __NV_SATFINITE) << 8), (unsigned)max |
	    ((unsigned)max << 8));
	snprintf(name, sizeof name, "%s: the largest finite value is its own code", f.name);
	bits(name, enc_f(f, maxf, __NV_SATFINITE), (unsigned)max);
	snprintf(name, sizeof name, "%s: just below the overflow tie stays finite", f.name);
	bits(name, enc_f(f, below, __NV_NOSAT), (unsigned)max);
	snprintf(name, sizeof name, "%s: just above the overflow tie is not finite without saturation", f.name);
	bits(name, enc_f(f, above, __NV_NOSAT), (unsigned)over_nosat);
	snprintf(name, sizeof name, "%s: just above the overflow tie saturates to the largest finite code", f.name);
	bits(name, enc_f(f, above, __NV_SATFINITE), (unsigned)max);
	snprintf(name, sizeof name, "%s: a tie at the overflow point follows the even-code rule", f.name);
	bits(name, enc_f(f, tie, __NV_NOSAT),
	    f.overflow_inclusive ? (unsigned)over_nosat : (unsigned)max);

	const float tiny = (float)ref_decode(f, 1);
	snprintf(name, sizeof name, "%s: half the smallest subnormal ties to zero", f.name);
	bits(name, enc_f(f, tiny / 2, __NV_SATFINITE), 0u);
	snprintf(name, sizeof name, "%s: just above half the smallest subnormal rounds up", f.name);
	bits(name, enc_f(f, nextafterf(tiny / 2, 1.0f), __NV_SATFINITE), 1u);
	snprintf(name, sizeof name, "%s: one and a half smallest subnormals tie to the even code", f.name);
	bits(name, enc_f(f, tiny * 1.5f, __NV_SATFINITE), 2u);
	snprintf(name, sizeof name, "%s: a tiny negative underflows to negative zero", f.name);
	bits(name, enc_f(f, -1.0e-30f, __NV_SATFINITE), 0x80u);
	snprintf(name, sizeof name, "%s: negative zero and zero keep their signs", f.name);
	bits(name, enc_f(f, -0.0f, __NV_SATFINITE) | (enc_f(f, 0.0f, __NV_SATFINITE) << 8),
	    0x80u);
}

/* The classes: construction (saturating), the x2 and x4 lane order. */
template <class S, class S2, class S4>
static void check_classes(const fmt &f)
{
	char name[112];
	const int a = (int)enc_f(f, 1.5f, __NV_SATFINITE);
	const int b = (int)enc_f(f, -3.0f, __NV_SATFINITE);
	const int c = (int)enc_f(f, 0.25f, __NV_SATFINITE);
	const int d = (int)enc_f(f, 48.0f, __NV_SATFINITE);
	S one(1.5f);
	S big(1.0e9f);
	S fromd(-3.0);
	S fromi(48);
	S2 p(make_float2(1.5f, -3.0f));
	S4 q(make_float4(1.5f, -3.0f, 0.25f, 48.0f));
	const float2 pf = float2(p);
	const float4 qf = float4(q);
	const __half2 ph = __half2(p);

	snprintf(name, sizeof name, "%s: the float constructor stores the nearest code", f.name);
	bits(name, one.__x, (unsigned)a);
	snprintf(name, sizeof name, "%s: the constructor saturates a huge value", f.name);
	bits(name, big.__x, (unsigned)f.max_code);
	snprintf(name, sizeof name, "%s: the double and integer constructors store the nearest code", f.name);
	bits(name, fromd.__x | ((unsigned)fromi.__x << 8), (unsigned)b | ((unsigned)d << 8));
	snprintf(name, sizeof name, "%s: x2 holds the first lane in the low byte", f.name);
	bits(name, p.__x, (unsigned)a | ((unsigned)b << 8));
	snprintf(name, sizeof name, "%s: x4 holds the first lane in the low byte", f.name);
	bits(name, q.__x, (unsigned)a | ((unsigned)b << 8) | ((unsigned)c << 16) |
	    ((unsigned)d << 24));
	snprintf(name, sizeof name, "%s: x2 converts back to float2, low lane first", f.name);
	truth(name, pf.x == 1.5f && pf.y == -3.0f);
	snprintf(name, sizeof name, "%s: x4 converts back to float4, low lane first", f.name);
	truth(name, qf.x == 1.5f && qf.y == -3.0f && qf.z == 0.25f && qf.w == 48.0f);
	snprintf(name, sizeof name, "%s: x2 converts to half2, low lane first", f.name);
	truth(name, __low2float(ph) == 1.5f && __high2float(ph) == -3.0f);
	snprintf(name, sizeof name, "%s: x2 from half2 and from bfloat162 agree with float2", f.name);
	bits(name, S2(__floats2half2_rn(1.5f, -3.0f)).__x, p.__x);
	bits(name, S2(__floats2bfloat162_rn(1.5f, -3.0f)).__x, p.__x);
	snprintf(name, sizeof name, "%s: x4 from two half2 and two bfloat162 agree with float4", f.name);
	bits(name, S4(__floats2half2_rn(1.5f, -3.0f),
	    __floats2half2_rn(0.25f, 48.0f)).__x, q.__x);
	bits(name, S4(__floats2bfloat162_rn(1.5f, -3.0f),
	    __floats2bfloat162_rn(0.25f, 48.0f)).__x, q.__x);
}

/* The way ggml reads a code: through the type, from a wider integer. */
static void check_ggml_shapes(void)
{
	const unsigned int word = 0x38u;	/* e4m3 1.0 */
	const __nv_fp8_e4m3 viewed = *reinterpret_cast<const __nv_fp8_e4m3 *>(&word);
	__nv_fp8_e4m3 assigned;
	const __nv_fp8x2_e4m3 pair = __nv_fp8x2_e4m3(make_float2(448.0f, 0.5f));

	assigned.__x = 0x40;
	truth("e4m3: a code read through a pointer cast converts to float",
	    (float)viewed == 1.0f && static_cast<float>(viewed) == 1.0f);
	truth("e4m3: a code assigned to the storage member converts to float",
	    static_cast<float>(assigned) == 2.0f);
	truth("e4m3: ue4m3 scale 0x7E decodes to 448",
	    (float)__nv_fp8_e4m3(448.0f) == 448.0f);
	bits("e4m3x2: the storage word is two codes, first lane low",
	    pair.__x, 0x307Eu);
	bits("e4m3: the halfraw converter and the class agree on 0x7E",
	    __half2float(__half(__nv_cvt_fp8_to_halfraw(0x7E, __NV_E4M3))) ==
	    (float)__nv_fp8_e4m3(448.0f), 1u);
	bits("e5m2: the largest finite value is 57344",
	    __nv_fp8_e5m2(70000.0f).__x, 0x7Bu);
}

/* The converters of whole pairs, against the converters of one. */
static void check_pair_converters(void)
{
	const __half2_raw h2 = __nv_cvt_fp8x2_to_halfraw2(0x7E38, __NV_E4M3);
	const __half2 expect2 = __floats2half2_rn(1.0f, 448.0f);
	const __nv_bfloat162 b2 = __floats2bfloat162_rn(1.0f, 448.0f);
	const __half2_raw expect2_raw = expect2;
	const __nv_bfloat162_raw b2_raw = b2;
	const __nv_fp8x2_storage_t s = __nv_cvt_float2_to_fp8x2(
	    make_float2(1.0f, 448.0f), __NV_SATFINITE, __NV_E4M3);
	const __nv_fp8x2_storage_t sd = __nv_cvt_double2_to_fp8x2(
	    make_double2(1.0, 448.0), __NV_SATFINITE, __NV_E4M3);
	const __nv_fp8x2_storage_t sh = __nv_cvt_halfraw2_to_fp8x2(expect2_raw,
	    __NV_SATFINITE, __NV_E4M3);
	const __nv_fp8x2_storage_t sb = __nv_cvt_bfloat162raw_to_fp8x2(b2_raw,
	    __NV_SATFINITE, __NV_E4M3);

	bits("e4m3: the pair half converter decodes the low code first",
	    h2.x, expect2_raw.x);
	bits("e4m3: float2 pair converter", s, 0x7E38u);
	bits("e4m3: double2 pair converter", sd, 0x7E38u);
	bits("e4m3: half pair converter", sh, 0x7E38u);
	bits("e4m3: bfloat16 pair converter", sb, 0x7E38u);
}

int main(void)
{
	const fmt *formats[] = { &k_e4m3, &k_e5m2 };

	for (const fmt *f : formats) {
		check_decode(*f);
		check_roundtrip(*f);
		check_encode_sweeps(*f);
		check_ties(*f);
		check_special(*f);
	}
	check_classes<__nv_fp8_e4m3, __nv_fp8x2_e4m3, __nv_fp8x4_e4m3>(k_e4m3);
	check_classes<__nv_fp8_e5m2, __nv_fp8x2_e5m2, __nv_fp8x4_e5m2>(k_e5m2);
	check_ggml_shapes();
	check_pair_converters();
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* __CUDA_ARCH__ */
