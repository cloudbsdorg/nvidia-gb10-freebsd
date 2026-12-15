// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// fp4_test.cu - cuda-native SDK test input (Track #2433): cuda_fp4.h, the
// 4-bit floating-point format E2M1 of the CUDA Math API.
//
// Host side (clang -x cuda --cuda-host-only, linked and run): main() checks
// the host path against a reference built here, apart from the header:
//   - the 16 codes and their values, from the definition (1 sign, 2 exponent
//     bits with bias 1, 1 mantissa bit: 0, 0.5, 1, 1.5, 2, 3, 4, 6);
//   - every half and bfloat16 value and a binary32 sweep against a
//     brute-force search of the table, in each of the four rounding modes;
//   - the round trip of every code, ties, infinity, NaN, saturation, the
//     subnormal 0.5, the signs of zero, the x2 and x4 nibble order and the
//     class conversions ggml's NVFP4 path uses.
// It prints one "ok" or "FAIL" line per check and returns the failures.
//
// Device side (clang -x cuda --cuda-device-only -S, for sm_120a): one kernel
// per form, each preceded by a line "// isa: KERNEL|REGEX" (or "// isa-no:").

#include <math.h>
#include <stdio.h>

#include <cuda_fp4.h>
#include <vector_functions.h>

static_assert(sizeof(__nv_fp4_e2m1) == 1 && alignof(__nv_fp4_e2m1) == 1,
    "__nv_fp4_e2m1 is one byte");
static_assert(sizeof(__nv_fp4x2_e2m1) == 1 && alignof(__nv_fp4x2_e2m1) == 1,
    "__nv_fp4x2_e2m1 is one byte (two nibbles)");
static_assert(sizeof(__nv_fp4x4_e2m1) == 2 && alignof(__nv_fp4x4_e2m1) == 2,
    "__nv_fp4x4_e2m1 is 2 bytes aligned to 2");
static_assert(__is_trivially_copyable(__nv_fp4_e2m1) &&
    __is_trivially_copyable(__nv_fp4x2_e2m1) &&
    __is_trivially_copyable(__nv_fp4x4_e2m1),
    "the types are usable in __shared__ arrays and as kernel parameters");
static_assert(__is_trivially_constructible(__nv_fp4x4_e2m1),
    "a default-constructed value is uninitialised, not ill-formed");
static_assert(sizeof(__nv_fp4_storage_t) == 1 &&
    sizeof(__nv_fp4x2_storage_t) == 1 && sizeof(__nv_fp4x4_storage_t) == 2,
    "the storage types are 1, 1 and 2 bytes");

#if defined(__CUDA_ARCH__)

// isa: k_f32x2_to_e2m1x2|cvt\.rn\.satfinite\.e2m1x2\.f32
extern "C" __global__ void k_f32x2_to_e2m1x2(const float2 *in,
    unsigned char *out)
{
	out[0] = __nv_cvt_float2_to_fp4x2(in[0], __NV_E2M1, cudaRoundNearest);
}

// isa: k_ctor_e2m1x4|cvt\.rn\.satfinite\.e2m1x2\.f32
extern "C" __global__ void k_ctor_e2m1x4(const float4 *in, __nv_fp4x4_e2m1 *out)
{
	out[0] = __nv_fp4x4_e2m1(in[0]);
}

// isa: k_e2m1x2_to_half2|cvt\.rn\.f16x2\.e2m1x2
extern "C" __global__ void k_e2m1x2_to_half2(const unsigned char *in,
    __half2 *out)
{
	const __half2_raw r = __nv_cvt_fp4x2_to_halfraw2(in[0], __NV_E2M1);

	out[0] = r;
}

// isa: k_e2m1x4_to_float4|cvt\.rn\.f16x2\.e2m1x2
extern "C" __global__ void k_e2m1x4_to_float4(const __nv_fp4x4_e2m1 *in,
    float4 *out)
{
	out[0] = float4(in[0]);
}

/* No PTX form rounds toward zero: the software path, no cvt to e2m1. */
// isa: k_f32_rz|shr\.
// isa-no: k_f32_rz|cvt\.rn\.satfinite\.e2m1x2
extern "C" __global__ void k_f32_rz(const float *in, unsigned char *out)
{
	out[0] = __nv_cvt_float_to_fp4(in[0], __NV_E2M1, cudaRoundZero);
}

#else /* host side */

#include "check.h"

/* The table of the format, written once as data: the values of the eight
 * magnitudes, by code. */
static const double k_magnitude[8] = { 0.0, 0.5, 1.0, 1.5, 2.0, 3.0, 4.0, 6.0 };
static const int k_max_code = 7;
static const double k_max_value = 6.0;

/* ref_decode: the value of a code from the definition of the format. */
static double ref_decode(int code)
{
	const int sign = (code >> 3) & 1;
	const int e = (code >> 1) & 3;
	const int m = code & 1;
	const double v = e == 0 ? 0.5 * m : ldexp(1.0 + 0.5 * m, e - 1);

	return sign ? -v : v;
}

/* ref_encode: the code of v in a rounding mode, by search of the table.  A
 * value beyond the range saturates; a NaN is the largest finite value. */
static int ref_encode(double v, enum cudaRoundMode mode)
{
	const int sign = signbit(v) ? 8 : 0;
	const double a = fabs(v);
	int lo = 0, best = 0;
	double best_err;

	if (isnan(v))
		return k_max_code;
	if (a >= k_max_value)
		return sign | k_max_code;
	for (int c = 0; c <= k_max_code; c++)
		if (k_magnitude[c] <= a)
			lo = c;
	switch (mode) {
	case cudaRoundZero:
		return sign | lo;
	case cudaRoundPosInf:
		return sign | (sign ? lo : (k_magnitude[lo] == a ? lo : lo + 1));
	case cudaRoundMinInf:
		return sign | (sign ? (k_magnitude[lo] == a ? lo : lo + 1) : lo);
	default:
		break;
	}
	best_err = fabs(a - k_magnitude[0]);
	for (int c = 1; c <= k_max_code; c++) {
		const double err = fabs(a - k_magnitude[c]);

		if (err < best_err || (err == best_err && (c & 1) == 0)) {
			best = c;
			best_err = err;
		}
	}
	return sign | best;
}

static const enum cudaRoundMode k_modes[] = { cudaRoundNearest, cudaRoundZero,
    cudaRoundPosInf, cudaRoundMinInf };
static const char *const k_mode_names[] = { "nearest", "zero", "+infinity",
    "-infinity" };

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

static void check_decode(void)
{
	int bad_half = 0, bad_class = 0, bad_zero = 0;

	for (int code = 0; code < 16; code++) {
		const double want = ref_decode(code);
		const __half_raw h = __nv_cvt_fp4_to_halfraw(
		    (__nv_fp4_storage_t)code, __NV_E2M1);
		const float hf = __half2float(__half(h));
		__nv_fp4_e2m1 a;
		float cf;

		a.__x = (__nv_fp4_storage_t)code;
		cf = (float)a;
		bad_half += !(hf == (float)want && signbit(hf) == signbit(want));
		bad_class += !(cf == (float)want && signbit(cf) == signbit(want));
		bad_zero += (want == 0.0 && signbit(want) != signbit(cf));
	}
	truth("e2m1: all 16 codes decode to the half the definition gives",
	    bad_half == 0);
	truth("e2m1: all 16 codes decode to the float through the class",
	    bad_class == 0);
	truth("e2m1: the sign of the zero code survives the decode",
	    bad_zero == 0);
}

static void check_roundtrip(void)
{
	int bad_f = 0, bad_d = 0, bad_h = 0;

	for (int code = 0; code < 16; code++) {
		const double v = ref_decode(code);
		const __half h = __float2half((float)v);

		bad_f += __nv_cvt_float_to_fp4((float)v, __NV_E2M1,
		    cudaRoundNearest) != code;
		bad_d += __nv_cvt_double_to_fp4(v, __NV_E2M1, cudaRoundNearest) !=
		    code;
		bad_h += __nv_cvt_halfraw_to_fp4(h, __NV_E2M1,
		    cudaRoundNearest) != code;
	}
	truth("e2m1: every code round-trips through float", bad_f == 0);
	truth("e2m1: every code round-trips through double", bad_d == 0);
	truth("e2m1: every code round-trips through half", bad_h == 0);
}

static void check_sweeps(void)
{
	char name[96];
	const int sweep = 1 << 18;

	for (int mi = 0; mi < 4; mi++) {
		const enum cudaRoundMode mode = k_modes[mi];
		int bad_half = 0, bad_bf = 0, bad_flt = 0;
		unsigned int rng = 777u;

		for (unsigned int u = 0; u < 65536u; u++) {
			const __half_raw hr = { (unsigned short)u };
			const __nv_bfloat16_raw br = { (unsigned short)u };
			const float hv = __half2float(__half(hr));
			const float bv = __bfloat162float(__nv_bfloat16(br));

			if (!isnan(hv))
				bad_half += __nv_cvt_halfraw_to_fp4(hr, __NV_E2M1,
				    mode) != ref_encode(hv, mode);
			if (!isnan(bv))
				bad_bf += __nv_cvt_bfloat16raw_to_fp4(br, __NV_E2M1,
				    mode) != ref_encode(bv, mode);
		}
		for (int i = 0; i < sweep; i++) {
			const unsigned int r1 = xorshift32(&rng);
			const unsigned int r2 = xorshift32(&rng);
			float x = ldexpf(1.0f + (float)(r1 >> 9) / 8388608.0f,
			    (int)(r2 % 14u) - 8);

			if (r2 & 0x80000000u)
				x = -x;
			bad_flt += __nv_cvt_float_to_fp4(x, __NV_E2M1, mode) !=
			    ref_encode(x, mode);
		}
		snprintf(name, sizeof name,
		    "e2m1: all 65536 half values encode as the table says, rounding %s",
		    k_mode_names[mi]);
		truth(name, bad_half == 0);
		snprintf(name, sizeof name,
		    "e2m1: all 65536 bfloat16 values encode as the table says, rounding %s",
		    k_mode_names[mi]);
		truth(name, bad_bf == 0);
		snprintf(name, sizeof name,
		    "e2m1: %d binary32 values encode as the table says, rounding %s",
		    sweep, k_mode_names[mi]);
		truth(name, bad_flt == 0);
	}
}

static void check_special(void)
{
	int bad_tie = 0, bad_up = 0, bad_down = 0;

	for (int c = 0; c < k_max_code; c++) {
		const float mid = (float)((k_magnitude[c] + k_magnitude[c + 1]) / 2);
		const int even = (c % 2 == 0) ? c : c + 1;

		bad_tie += __nv_cvt_float_to_fp4(mid, __NV_E2M1, cudaRoundNearest) !=
		    even;
		bad_tie += __nv_cvt_float_to_fp4(-mid, __NV_E2M1,
		    cudaRoundNearest) != (even | 8);
		bad_up += __nv_cvt_float_to_fp4(nextafterf(mid, INFINITY), __NV_E2M1,
		    cudaRoundNearest) != c + 1;
		bad_down += __nv_cvt_float_to_fp4(nextafterf(mid, 0.0f), __NV_E2M1,
		    cudaRoundNearest) != c;
	}
	truth("e2m1: the tie between adjacent codes goes to the even code",
	    bad_tie == 0);
	truth("e2m1: one binary32 step above a tie rounds up", bad_up == 0);
	truth("e2m1: one binary32 step below a tie rounds down", bad_down == 0);
	bits("e2m1: infinity saturates to plus and minus six",
	    __nv_cvt_float_to_fp4(INFINITY, __NV_E2M1, cudaRoundNearest) |
	    (__nv_cvt_float_to_fp4(-INFINITY, __NV_E2M1, cudaRoundNearest) << 8),
	    0x0F07u);
	bits("e2m1: a huge value saturates to six",
	    __nv_cvt_double_to_fp4(1.0e300, __NV_E2M1, cudaRoundNearest), 7u);
	bits("e2m1: five is a tie between four and six and goes to the even code",
	    __nv_cvt_float_to_fp4(5.0f, __NV_E2M1, cudaRoundNearest), 6u);
	bits("e2m1: just above five rounds to six",
	    __nv_cvt_float_to_fp4(nextafterf(5.0f, 9.0f), __NV_E2M1,
	    cudaRoundNearest), 7u);
	bits("e2m1: NaN encodes to the largest finite value",
	    __nv_cvt_float_to_fp4(NAN, __NV_E2M1, cudaRoundNearest), 7u);
	bits("e2m1: a quarter is a tie between zero and one half, and goes to zero",
	    __nv_cvt_float_to_fp4(0.25f, __NV_E2M1, cudaRoundNearest), 0u);
	bits("e2m1: just above a quarter is the subnormal one half",
	    __nv_cvt_float_to_fp4(nextafterf(0.25f, 1.0f), __NV_E2M1,
	    cudaRoundNearest), 1u);
	bits("e2m1: a tiny negative underflows to negative zero",
	    __nv_cvt_float_to_fp4(-1.0e-30f, __NV_E2M1, cudaRoundNearest), 8u);
	bits("e2m1: negative zero and zero keep their signs",
	    __nv_cvt_float_to_fp4(-0.0f, __NV_E2M1, cudaRoundNearest) |
	    (__nv_cvt_float_to_fp4(0.0f, __NV_E2M1, cudaRoundNearest) << 8), 8u);
}

/* The classes and the nibble order. */
static void check_classes(void)
{
	const __nv_fp4_e2m1 one(1.5f);
	const __nv_fp4_e2m1 big(100.0f);
	const __nv_fp4_e2m1 from_int(3);
	const __nv_fp4x2_e2m1 pair(make_float2(1.5f, -3.0f));
	const __nv_fp4x4_e2m1 quad(make_float4(1.5f, -3.0f, 0.5f, 6.0f));
	const float2 pf = float2(pair);
	const float4 qf = float4(quad);
	const __half2 ph = __half2(pair);

	bits("e2m1: the float constructor stores the nearest code", one.__x, 3u);
	bits("e2m1: the constructor saturates a huge value", big.__x, 7u);
	bits("e2m1: the integer constructor stores the nearest code",
	    from_int.__x, 5u);
	bits("e2m1x2: the first lane is the low nibble", pair.__x, 0xD3u);
	bits("e2m1x4: the first lane is the lowest nibble", quad.__x, 0x7 << 12 |
	    0x1 << 8 | 0xD << 4 | 0x3);
	truth("e2m1x2: converts back to float2, first lane first",
	    pf.x == 1.5f && pf.y == -3.0f);
	truth("e2m1x4: converts back to float4, first lane first",
	    qf.x == 1.5f && qf.y == -3.0f && qf.z == 0.5f && qf.w == 6.0f);
	truth("e2m1x2: converts to half2, first lane first",
	    __low2float(ph) == 1.5f && __high2float(ph) == -3.0f);
	bits("e2m1x2: from half2 and from bfloat162 agree with float2",
	    __nv_fp4x2_e2m1(__floats2half2_rn(1.5f, -3.0f)).__x |
	    (__nv_fp4x2_e2m1(__floats2bfloat162_rn(1.5f, -3.0f)).__x << 8),
	    pair.__x | ((unsigned)pair.__x << 8));
	bits("e2m1x4: from two half2 agrees with float4",
	    __nv_fp4x4_e2m1(__floats2half2_rn(1.5f, -3.0f),
	    __floats2half2_rn(0.5f, 6.0f)).__x, quad.__x);
	bits("e2m1x4: from two bfloat162 agrees with float4",
	    __nv_fp4x4_e2m1(__floats2bfloat162_rn(1.5f, -3.0f),
	    __floats2bfloat162_rn(0.5f, 6.0f)).__x, quad.__x);
	bits("e2m1x4: from double4 agrees with float4",
	    __nv_fp4x4_e2m1(make_double4(1.5, -3.0, 0.5, 6.0)).__x, quad.__x);
}

/* The way ggml's NVFP4 path splits a quad and decodes the halves. */
static void check_ggml_shapes(void)
{
	const __nv_fp4x4_e2m1 q(make_float4(1.0f, 2.0f, 3.0f, 4.0f));
	const __nv_fp4x4_storage_t q_storage = q.__x;
	const __nv_fp4x2_storage_t q_lo = static_cast<__nv_fp4x2_storage_t>(q_storage);
	const __nv_fp4x2_storage_t q_hi =
	    static_cast<__nv_fp4x2_storage_t>(q_storage >> 8U);
	const __half2_raw lo = __nv_cvt_fp4x2_to_halfraw2(q_lo, __NV_E2M1);
	const __half2_raw hi = __nv_cvt_fp4x2_to_halfraw2(q_hi, __NV_E2M1);
	const __half2 hl = lo, hh = hi;

	truth("e2m1: the low byte of a quad is its first two lanes",
	    __low2float(hl) == 1.0f && __high2float(hl) == 2.0f);
	truth("e2m1: the high byte of a quad is its last two lanes",
	    __low2float(hh) == 3.0f && __high2float(hh) == 4.0f);
}

int main(void)
{
	check_decode();
	check_roundtrip();
	check_sweeps();
	check_special();
	check_classes();
	check_ggml_shapes();
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* __CUDA_ARCH__ */
