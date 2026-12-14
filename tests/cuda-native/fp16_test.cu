// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// fp16_test.cu - cuda-native SDK test input (Track #2433): cuda_fp16.h, the
// layout, the conversions and the first intrinsics.
//
// Host side (clang -x cuda --cuda-host-only, linked and run): main() checks
// the host path against bit-exact expectations of the IEEE 754 binary16
// format, and sweeps every power of two in all four rounding modes against
// the closed form.  It prints one "ok" or "FAIL" line per check and returns
// the number of failures.
//
// Device side (clang -x cuda --cuda-device-only -S): one kernel per
// intrinsic, each preceded by a line
//
//	// isa: KERNEL|INSTRUCTION
//
// which names the PTX instruction the kernel must lower to.  The suite
// (tests/cuda_native_fp16_test.sh) reads those lines and greps the PTX of
// each kernel for its instruction, so an intrinsic that compiles to
// something else fails.

#include <stdio.h>

#include <cuda_fp16.h>

/* ---- layout: 2/2 and 4/4, checked on both sides ------------------------- */
static_assert(sizeof(__half) == 2 && alignof(__half) == 2,
    "__half is 2 bytes aligned to 2");
static_assert(sizeof(__half2) == 4 && alignof(__half2) == 4,
    "__half2 is 4 bytes aligned to 4");
static_assert(sizeof(__half_raw) == 2 && sizeof(__half2_raw) == 4,
    "the raw types have the size of what they hold");
static_assert(__is_trivially_copyable(__half) &&
    __is_trivially_copyable(__half2),
    "the types are usable in __shared__ arrays and as kernel parameters");

/* ---- device side: one kernel per intrinsic ------------------------------ */
#if defined(__CUDA_ARCH__)

/* __half and __half2 in __shared__ arrays, and as kernel parameters. */
// isa: k_shared_and_params|st.shared.b16
// isa: k_shared_and_params|ld.shared.b16
extern "C" __global__ void k_shared_and_params(__half a, __half2 b,
    float *out)
{
	__shared__ __half sh[64];
	__shared__ __half2 sh2[32];

	sh[threadIdx.x] = a;
	sh2[threadIdx.x] = b;
	__syncthreads();
	out[0] = __half2float(sh[threadIdx.x]) + __low2float(sh2[threadIdx.x]);
}

// isa: k_float2half|cvt.rn.f16.f32
extern "C" __global__ void k_float2half(const float *in, __half *out)
{
	out[0] = __float2half(in[0]);
}

// isa: k_float2half_rz|cvt.rz.f16.f32
extern "C" __global__ void k_float2half_rz(const float *in, __half *out)
{
	out[0] = __float2half_rz(in[0]);
}

// isa: k_float2half_rd|cvt.rm.f16.f32
extern "C" __global__ void k_float2half_rd(const float *in, __half *out)
{
	out[0] = __float2half_rd(in[0]);
}

// isa: k_float2half_ru|cvt.rp.f16.f32
extern "C" __global__ void k_float2half_ru(const float *in, __half *out)
{
	out[0] = __float2half_ru(in[0]);
}

// isa: k_half2float|cvt.f32.f16
extern "C" __global__ void k_half2float(const __half *in, float *out)
{
	out[0] = __half2float(in[0]);
}

// isa: k_float22half2_rn|cvt.rn.f16x2.f32
extern "C" __global__ void k_float22half2_rn(const float2 *in, __half2 *out)
{
	out[0] = __float22half2_rn(in[0]);
}

// isa: k_half22float2|cvt.f32.f16
extern "C" __global__ void k_half22float2(const __half2 *in, float2 *out)
{
	out[0] = __half22float2(in[0]);
}

// isa: k_low2float|cvt.f32.f16
extern "C" __global__ void k_low2float(const __half2 *in, float *out)
{
	out[0] = __low2float(in[0]);
}

// isa: k_high2float|cvt.f32.f16
extern "C" __global__ void k_high2float(const __half2 *in, float *out)
{
	out[0] = __high2float(in[0]);
}

// isa: k_low2half|mov\.b32 [{]
extern "C" __global__ void k_low2half(const __half2 *in, __half *out)
{
	out[0] = __low2half(in[0]);
}

// isa: k_high2half|mov\.b32 [{]
extern "C" __global__ void k_high2half(const __half2 *in, __half *out)
{
	out[0] = __high2half(in[0]);
}

// isa: k_half2half2|mov\.b32 %[a-z]+[0-9]+, [{]
extern "C" __global__ void k_half2half2(const __half *in, __half2 *out)
{
	out[0] = __half2half2(in[0]);
}

// isa: k_halves2half2|mov\.b32 %[a-z]+[0-9]+, [{]
extern "C" __global__ void k_halves2half2(const __half *in, __half2 *out)
{
	out[0] = __halves2half2(in[0], in[1]);
}

// isa: k_lows2half2|mov\.b32 [{]
extern "C" __global__ void k_lows2half2(const __half2 *in, __half2 *out)
{
	out[0] = __lows2half2(in[0], in[1]);
}

// isa: k_highs2half2|mov\.b32 [{]
extern "C" __global__ void k_highs2half2(const __half2 *in, __half2 *out)
{
	out[0] = __highs2half2(in[0], in[1]);
}

#else /* host */

/* ---- host side: bit-exact expectations ---------------------------------- */
#include "check.h"

static void f32_to_f16(const char *name, unsigned int f, unsigned int want)
{
	__half h = __float2half(float_of_bits(f));

	bits(name, h.__x, want);
}

/* pow2_f16: the binary16 magnitude of 2^k, k from -24 to 15, which is exact. */
static unsigned int pow2_f16(int k)
{
	if (k >= -14)
		return (unsigned int)(k + 15) << 10;
	return 1u << (k + 24);		/* the binary16 subnormals */
}

int main(void)
{
	/* __float2half: round to nearest, ties to even. */
	f32_to_f16("__float2half 1.0", 0x3F800000u, 0x3C00u);
	f32_to_f16("__float2half -2.0", 0xC0000000u, 0xC000u);
	f32_to_f16("__float2half 0.5", 0x3F000000u, 0x3800u);
	f32_to_f16("__float2half +0.0", 0x00000000u, 0x0000u);
	f32_to_f16("__float2half -0.0", 0x80000000u, 0x8000u);
	f32_to_f16("__float2half 65504 (largest finite)", 0x477FE000u, 0x7BFFu);
	f32_to_f16("__float2half 65519", 0x477FEF00u, 0x7BFFu);
	f32_to_f16("__float2half 65520 (tie to even overflows)", 0x477FF000u,
	    0x7C00u);
	f32_to_f16("__float2half 2^-14 (smallest normal)", 0x38800000u, 0x0400u);
	f32_to_f16("__float2half 1023*2^-24 (largest subnormal)", 0x387FC000u,
	    0x03FFu);
	f32_to_f16("__float2half 1023.5*2^-24 (tie to even, rounds up)",
	    0x387FE000u, 0x0400u);
	f32_to_f16("__float2half 1022.5*2^-24 (tie to even, stays)",
	    0x387FA000u, 0x03FEu);
	f32_to_f16("__float2half 2^-24 (smallest subnormal)", 0x33800000u,
	    0x0001u);
	f32_to_f16("__float2half 0.75*2^-24 (rounds up)", 0x33400000u, 0x0001u);
	f32_to_f16("__float2half 1.5*2^-24 (tie to even)", 0x33C00000u, 0x0002u);
	f32_to_f16("__float2half 2^-25 (tie to even, to zero)", 0x33000000u,
	    0x0000u);
	f32_to_f16("__float2half 2^-126 (float subnormal, to zero)", 0x00000001u,
	    0x0000u);
	f32_to_f16("__float2half +inf", 0x7F800000u, 0x7C00u);
	f32_to_f16("__float2half -inf", 0xFF800000u, 0xFC00u);
	f32_to_f16("__float2half quiet NaN", 0x7FC00000u, 0x7E00u);
	f32_to_f16("__float2half negative quiet NaN", 0xFFC00000u, 0xFE00u);
	f32_to_f16("__float2half signalling NaN is quieted", 0x7F800001u, 0x7E00u);
	f32_to_f16("__float2half NaN keeps the top payload bits", 0x7FFFFFFFu,
	    0x7FFFu);
	f32_to_f16("__float2half 1+2^-11 (tie to even)", 0x3F801000u, 0x3C00u);
	f32_to_f16("__float2half 1+2^-10 (exact)", 0x3F802000u, 0x3C01u);

	/* The numeric conversions the type itself offers, each in one rounding. */
	bits("__half(double) 1+2^-11+2^-30",
	    __half(1.0 + 0x1p-11 + 0x1p-30).__x, 0x3C01u);
	bits("__half(double) 0.5", __half(0.5).__x, 0x3800u);
	bits("__half(int) 67371009 overflows to inf",
	    __half(67371009).__x, 0x7C00u);
	bits("__half(unsigned) 2", __half(2u).__x, 0x4000u);
	bits("__half(int) -2", __half(-2).__x, 0xC000u);
	bits("__half(float) 1.0", __half(1.0f).__x, 0x3C00u);
	bits("__half -> float", bits_of_float((float)__half(1.0f)),
	    0x3F800000u);

	/* Every integer up to 2048 is exact in binary16: the conversion must
	 * agree with the float path, which is exact there too. */
	{
		int i, bad = 0, n = 0;

		for (i = 0; i <= 2048; i++) {
			unsigned short got = __half(i).__x;
			unsigned short want = __float2half((float)i).__x;

			if (got != want && bad++ < 5)
				printf("FAIL __half(%d): got 0x%04x want 0x%04x\n",
				    i, got, want);
			n++;
		}
		if (bad == 0) {
			cn_pass++;
			printf("ok   every integer from 0 to 2048 (%d conversions)\n",
			    n);
		} else {
			cn_fail++;
			printf("FAIL %d of %d integers from 0 to 2048 convert wrongly (first 5 above)\n",
			    bad, n);
		}
	}

	/* Every power of two as a double, both signs: exact in binary32, so the
	 * double conversion and the float one must agree. */
	{
		int k, s, bad = 0, n = 0;

		for (k = -149; k <= 127; k++) {
			for (s = 0; s < 2; s++) {
				double d = ldexp(1.0, k) * (s ? -1.0 : 1.0);
				unsigned short got = __half(d).__x;
				unsigned short want =
				    __float2half((float)d).__x;

				if (got != want && bad++ < 5)
					printf("FAIL __half(2^%d sign %d): got 0x%04x want 0x%04x\n",
					    k, s, got, want);
				n++;
			}
		}
		if (bad == 0) {
			cn_pass++;
			printf("ok   every power of two as a double, both signs (%d conversions)\n",
			    n);
		} else {
			cn_fail++;
			printf("FAIL %d of %d doubles convert wrongly (first 5 above)\n",
			    bad, n);
		}
	}

	/* The directed rounding forms. */
	{
		__half h;

		h = __float2half_rn(float_of_bits(0x3F801000u));
		bits("__float2half_rn 1+2^-11", h.__x, 0x3C00u);
		h = __float2half_rz(float_of_bits(0x3F801000u));
		bits("__float2half_rz 1+2^-11", h.__x, 0x3C00u);
		h = __float2half_rd(float_of_bits(0x3F801000u));
		bits("__float2half_rd 1+2^-11", h.__x, 0x3C00u);
		h = __float2half_ru(float_of_bits(0x3F801000u));
		bits("__float2half_ru 1+2^-11", h.__x, 0x3C01u);
		h = __float2half_rz(float_of_bits(0x3F802000u));
		bits("__float2half_rz 1+2^-10 is exact", h.__x, 0x3C01u);
		h = __float2half_rd(float_of_bits(0x3F802000u));
		bits("__float2half_rd 1+2^-10 is exact", h.__x, 0x3C01u);
		h = __float2half_ru(float_of_bits(0x3F802000u));
		bits("__float2half_ru 1+2^-10 is exact", h.__x, 0x3C01u);
		h = __float2half_rd(float_of_bits(0xBF801000u));
		bits("__float2half_rd -(1+2^-11)", h.__x, 0xBC01u);
		h = __float2half_ru(float_of_bits(0xBF801000u));
		bits("__float2half_ru -(1+2^-11)", h.__x, 0xBC00u);
		h = __float2half_rn(float_of_bits(0x7149F2CAu));
		bits("__float2half_rn 1e30 overflows to inf", h.__x, 0x7C00u);
		h = __float2half_rz(float_of_bits(0x7149F2CAu));
		bits("__float2half_rz 1e30 stays finite", h.__x, 0x7BFFu);
		h = __float2half_rd(float_of_bits(0x7149F2CAu));
		bits("__float2half_rd 1e30 stays finite", h.__x, 0x7BFFu);
		h = __float2half_ru(float_of_bits(0x7149F2CAu));
		bits("__float2half_ru 1e30 overflows to inf", h.__x, 0x7C00u);
		h = __float2half_rd(float_of_bits(0xF149F2CAu));
		bits("__float2half_rd -1e30 overflows to -inf", h.__x, 0xFC00u);
		h = __float2half_ru(float_of_bits(0xF149F2CAu));
		bits("__float2half_ru -1e30 stays finite", h.__x, 0xFBFFu);
		h = __float2half_ru(float_of_bits(0x33000000u));
		bits("__float2half_ru 2^-25 rounds up to the smallest subnormal",
		    h.__x, 0x0001u);
		h = __float2half_rd(float_of_bits(0xB3000000u));
		bits("__float2half_rd -2^-25 rounds down to the smallest subnormal",
		    h.__x, 0x8001u);
		/* Below half the smallest subnormal, where the fraction is 0. */
		h = __float2half_ru(float_of_bits(0x32800000u));
		bits("__float2half_ru 2^-26 rounds up", h.__x, 0x0001u);
		h = __float2half_rd(float_of_bits(0xB2800000u));
		bits("__float2half_rd -2^-26 rounds down", h.__x, 0x8001u);
		h = __float2half_rn(float_of_bits(0x32800000u));
		bits("__float2half_rn 2^-26 is zero", h.__x, 0x0000u);
		h = __float2half_rz(float_of_bits(0x32800000u));
		bits("__float2half_rz 2^-26 is zero", h.__x, 0x0000u);
		h = __float2half_ru(float_of_bits(0x80000000u));
		bits("__float2half_ru -0.0 stays -0.0", h.__x, 0x8000u);
		h = __float2half_ru(float_of_bits(0x00000000u));
		bits("__float2half_ru +0.0 stays +0.0", h.__x, 0x0000u);
	}

	/* Every power of two, both signs, in all four modes: the closed form. */
	{
		int k, s, bad = 0, n = 0;

		for (k = -149; k <= 127; k++) {
			for (s = 0; s < 2; s++) {
				unsigned int fb = pow2_bits(k) |
				    (s ? 0x80000000u : 0u);
				unsigned short sign = s ? 0x8000u : 0u;
				unsigned short wrn, wrz, wrd, wru;
				__half h;

				if (k <= -25) {
					wrn = sign;
					wrz = sign;
					wrd = (unsigned short)(sign |
					    (s ? 1u : 0u));
					wru = (unsigned short)(sign |
					    (s ? 0u : 1u));
				} else if (k <= 15) {
					wrn = wrz = wrd = wru =
					    (unsigned short)(sign | pow2_f16(k));
				} else {
					wrn = (unsigned short)(sign | 0x7C00u);
					wrz = (unsigned short)(sign | 0x7BFFu);
					wrd = (unsigned short)(sign |
					    (s ? 0x7C00u : 0x7BFFu));
					wru = (unsigned short)(sign |
					    (s ? 0x7BFFu : 0x7C00u));
				}
				h = __float2half_rn(float_of_bits(fb));
				if (h.__x != wrn && bad++ < 5)
					printf("FAIL pow2 k=%d sign=%d rn: got 0x%04x want 0x%04x\n",
					    k, s, h.__x, wrn);
				h = __float2half_rz(float_of_bits(fb));
				if (h.__x != wrz && bad++ < 5)
					printf("FAIL pow2 k=%d sign=%d rz: got 0x%04x want 0x%04x\n",
					    k, s, h.__x, wrz);
				h = __float2half_rd(float_of_bits(fb));
				if (h.__x != wrd && bad++ < 5)
					printf("FAIL pow2 k=%d sign=%d rd: got 0x%04x want 0x%04x\n",
					    k, s, h.__x, wrd);
				h = __float2half_ru(float_of_bits(fb));
				if (h.__x != wru && bad++ < 5)
					printf("FAIL pow2 k=%d sign=%d ru: got 0x%04x want 0x%04x\n",
					    k, s, h.__x, wru);
				n += 4;
			}
		}
		if (bad == 0) {
			cn_pass++;
			printf("ok   every power of two, both signs, four modes (%d conversions)\n",
			    n);
		} else {
			cn_fail++;
			printf("FAIL every power of two, both signs, four modes: %d of %d conversions wrong (first 5 listed above)\n",
			    bad, n);
		}
	}

	/* __half2float: exact widening. */
	{
		static const struct {
			unsigned short h;
			unsigned int f;
			const char *name;
		} cases[] = {
			{ 0x3C00, 0x3F800000u, "__half2float 1.0" },
			{ 0xC000, 0xC0000000u, "__half2float -2.0" },
			{ 0x0000, 0x00000000u, "__half2float +0.0" },
			{ 0x8000, 0x80000000u, "__half2float -0.0" },
			{ 0x7BFF, 0x477FE000u, "__half2float largest finite" },
			{ 0x0400, 0x38800000u, "__half2float smallest normal" },
			{ 0x0001, 0x33800000u, "__half2float smallest subnormal" },
			{ 0x03FF, 0x387FC000u, "__half2float largest subnormal" },
			{ 0x7C00, 0x7F800000u, "__half2float +inf" },
			{ 0xFC00, 0xFF800000u, "__half2float -inf" },
			{ 0x7E00, 0x7FC00000u, "__half2float quiet NaN" },
			{ 0xFE00, 0xFFC00000u, "__half2float negative quiet NaN" },
			{ 0x7C01, 0x7FC02000u, "__half2float signalling NaN is quieted, payload kept" },
		};
		unsigned int i;

		for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
			__half_raw r;

			r.x = cases[i].h;
			bits(cases[i].name,
			    bits_of_float(__half2float(__half(r))),
			    cases[i].f);
		}
	}

	/* The packed pairs. */
	{
		__half lo, hi;
		__half2 h2;
		__half2_raw r2;
		float2 f2;

		lo = __float2half(1.0f);
		hi = __float2half(-2.0f);
		h2 = __halves2half2(lo, hi);
		bits("__halves2half2 packs low then high",
		    h2.x.__x | (h2.y.__x << 16), 0xC0003C00u);
		h2 = __floats2half2_rn(1.0f, -2.0f);
		bits("__floats2half2_rn packs low then high",
		    h2.x.__x | (h2.y.__x << 16), 0xC0003C00u);
		f2.x = 1.0f;
		f2.y = -2.0f;
		h2 = __float22half2_rn(f2);
		bits("__float22half2_rn packs x low, y high",
		    h2.x.__x | (h2.y.__x << 16), 0xC0003C00u);
		f2 = __half22float2(h2);
		bits("__half22float2 x", bits_of_float(f2.x), 0x3F800000u);
		bits("__half22float2 y", bits_of_float(f2.y), 0xC0000000u);
		bits("__low2float", bits_of_float(__low2float(h2)), 0x3F800000u);
		bits("__high2float", bits_of_float(__high2float(h2)),
		    0xC0000000u);
		bits("__low2half", __low2half(h2).__x, 0x3C00u);
		bits("__high2half", __high2half(h2).__x, 0xC000u);
		bits("__half2half2", __half2half2(lo).x.__x |
		    (__half2half2(lo).y.__x << 16), 0x3C003C00u);
		/* the raw view is the packed bits: low half in the low 16 */
		r2 = h2;
		bits("__half2_raw conversion", r2.x, 0xC0003C00u);
		{
			__half2 a = __floats2half2_rn(1.0f, 2.0f);
			__half2 b = __floats2half2_rn(3.0f, 4.0f);
			__half2 c;

			c = __lows2half2(a, b);
			bits("__lows2half2 takes the low halves",
			    c.x.__x | (c.y.__x << 16), 0x42003C00u);
			c = __highs2half2(a, b);
			bits("__highs2half2 takes the high halves",
			    c.x.__x | (c.y.__x << 16), 0x44004000u);
		}
	}

	printf("fp16 host: %d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* device */
