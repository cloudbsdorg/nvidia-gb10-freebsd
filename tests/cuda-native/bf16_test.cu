// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// bf16_test.cu - cuda-native SDK test input (Track #2433): cuda_bf16.h, the
// layout, the conversions and the first intrinsics.
//
// Host side (clang -x cuda --cuda-host-only, linked and run): main() checks
// the host path against bit-exact expectations of the bfloat16 format in all
// four rounding modes.  It prints one "ok" or "FAIL" line per check and
// returns the number of failures.
//
// Device side (clang -x cuda --cuda-device-only -S): one kernel per
// intrinsic, each preceded by a line
//
//	// isa: KERNEL|INSTRUCTION
//
// which names the PTX instruction the kernel must lower to.  The directed
// forms PTX has no bfloat16 instruction for (cvt.frnd2 for bf16 is .rn and
// .rz only) carry an isa line for the bit-rounding path and an isa-no line
// forbidding the cvt.rm/cvt.rp forms that do not exist.

#include <stdio.h>

#include <cuda_bf16.h>

/* ---- layout: 2/2 and 4/4, checked on both sides ------------------------- */
static_assert(sizeof(__nv_bfloat16) == 2 && alignof(__nv_bfloat16) == 2,
    "__nv_bfloat16 is 2 bytes aligned to 2");
static_assert(sizeof(__nv_bfloat162) == 4 && alignof(__nv_bfloat162) == 4,
    "__nv_bfloat162 is 4 bytes aligned to 4");
static_assert(sizeof(__nv_bfloat16_raw) == 2 &&
    sizeof(__nv_bfloat162_raw) == 4,
    "the bfloat16 raw types have the size of what they hold");
static_assert(__is_trivially_copyable(__nv_bfloat16) &&
    __is_trivially_copyable(__nv_bfloat162),
    "the types are usable in __shared__ arrays and as kernel parameters");

/* ---- device side: one kernel per intrinsic ------------------------------ */
#if defined(__CUDA_ARCH__)

/* __nv_bfloat16 and __nv_bfloat162 in __shared__ arrays and as parameters. */
// isa: k_bf16_shared_and_params|st.shared.b16
// isa: k_bf16_shared_and_params|ld.shared.b16
extern "C" __global__ void k_bf16_shared_and_params(__nv_bfloat16 a,
    __nv_bfloat162 b, float *out)
{
	__shared__ __nv_bfloat16 sb[64];
	__shared__ __nv_bfloat162 sb2[32];

	sb[threadIdx.x] = a;
	sb2[threadIdx.x] = b;
	__syncthreads();
	out[0] = __bfloat162float(sb[threadIdx.x]) +
	    __low2float(sb2[threadIdx.x]);
}

// isa: k_float2bfloat16|cvt.rn.bf16.f32
extern "C" __global__ void k_float2bfloat16(const float *in,
    __nv_bfloat16 *out)
{
	out[0] = __float2bfloat16(in[0]);
}

// isa: k_float2bfloat16_rz|cvt.rz.bf16.f32
extern "C" __global__ void k_float2bfloat16_rz(const float *in,
    __nv_bfloat16 *out)
{
	out[0] = __float2bfloat16_rz(in[0]);
}

/* No PTX form: cvt.frnd2 for bfloat16 is .rn and .rz only, so the rounding
 * is done on the bits (shr, and, selp, add). */
// isa: k_float2bfloat16_rd|shr\.u32
// isa-no: k_float2bfloat16_rd|cvt\.(rm|rp)\.bf16
extern "C" __global__ void k_float2bfloat16_rd(const float *in,
    __nv_bfloat16 *out)
{
	out[0] = __float2bfloat16_rd(in[0]);
}

// isa: k_float2bfloat16_ru|shr\.u32
// isa-no: k_float2bfloat16_ru|cvt\.(rm|rp)\.bf16
extern "C" __global__ void k_float2bfloat16_ru(const float *in,
    __nv_bfloat16 *out)
{
	out[0] = __float2bfloat16_ru(in[0]);
}

// isa: k_bfloat162float|cvt.f32.bf16
extern "C" __global__ void k_bfloat162float(const __nv_bfloat16 *in,
    float *out)
{
	out[0] = __bfloat162float(in[0]);
}

// isa: k_float22bfloat162_rn|cvt.rn.bf16x2.f32
extern "C" __global__ void k_float22bfloat162_rn(const float2 *in,
    __nv_bfloat162 *out)
{
	out[0] = __float22bfloat162_rn(in[0]);
}

// isa: k_bfloat1622float2|cvt.f32.bf16
extern "C" __global__ void k_bfloat1622float2(const __nv_bfloat162 *in,
    float2 *out)
{
	out[0] = __bfloat1622float2(in[0]);
}

// isa: k_low2bfloat16|mov\.b32 [{]
extern "C" __global__ void k_low2bfloat16(const __nv_bfloat162 *in,
    __nv_bfloat16 *out)
{
	out[0] = __low2bfloat16(in[0]);
}

// isa: k_high2bfloat16|mov\.b32 [{]
extern "C" __global__ void k_high2bfloat16(const __nv_bfloat162 *in,
    __nv_bfloat16 *out)
{
	out[0] = __high2bfloat16(in[0]);
}

// isa: k_bfloat162bfloat162|mov\.b32 %[a-z]+[0-9]+, [{]
extern "C" __global__ void k_bfloat162bfloat162(const __nv_bfloat16 *in,
    __nv_bfloat162 *out)
{
	out[0] = __bfloat162bfloat162(in[0]);
}

// isa: k_halves2bfloat162|mov\.b32 %[a-z]+[0-9]+, [{]
extern "C" __global__ void k_halves2bfloat162(const __nv_bfloat16 *in,
    __nv_bfloat162 *out)
{
	out[0] = __halves2bfloat162(in[0], in[1]);
}

// isa: k_lows2bfloat162|mov\.b32 [{]
extern "C" __global__ void k_lows2bfloat162(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __lows2bfloat162(in[0], in[1]);
}

// isa: k_highs2bfloat162|mov\.b32 [{]
extern "C" __global__ void k_highs2bfloat162(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __highs2bfloat162(in[0], in[1]);
}

#else /* host */

/* ---- host side: bit-exact expectations ---------------------------------- */
#include "check.h"

/*
 * bf16_case: one binary32 value in all four modes.  wrn/wrz/wrd/wru are the
 * bfloat16 encodings the mode must give.
 */
static void bf16_case(const char *name, unsigned int f, unsigned int wrn,
    unsigned int wrz, unsigned int wrd, unsigned int wru)
{
	char s[96];

	snprintf(s, sizeof s, "%s rn", name);
	bits(s, __float2bfloat16(float_of_bits(f)).__x, wrn);
	snprintf(s, sizeof s, "%s rz", name);
	bits(s, __float2bfloat16_rz(float_of_bits(f)).__x, wrz);
	snprintf(s, sizeof s, "%s rd", name);
	bits(s, __float2bfloat16_rd(float_of_bits(f)).__x, wrd);
	snprintf(s, sizeof s, "%s ru", name);
	bits(s, __float2bfloat16_ru(float_of_bits(f)).__x, wru);
}

/* pow2_bf16: the bfloat16 magnitude of 2^k, k from -133 to 127, exact. */
static unsigned int pow2_bf16(int k)
{
	if (k >= -126)
		return (unsigned int)(k + 127) << 7;
	return 1u << (k + 133);		/* the bfloat16 subnormals */
}

int main(void)
{
	/* bfloat16: the top 16 bits of the float, rounded. */
	bf16_case("1.0", 0x3F800000u, 0x3F80u, 0x3F80u, 0x3F80u, 0x3F80u);
	bf16_case("-2.0", 0xC0000000u, 0xC000u, 0xC000u, 0xC000u, 0xC000u);
	bf16_case("1+2^-8 (tie to even)", 0x3F808000u, 0x3F80u, 0x3F80u,
	    0x3F80u, 0x3F81u);
	bf16_case("1+3*2^-8 (tie, odd rounds up)", 0x3F818000u, 0x3F82u,
	    0x3F81u, 0x3F81u, 0x3F82u);
	bf16_case("1+2^-9", 0x3F80C000u, 0x3F81u, 0x3F80u, 0x3F80u, 0x3F81u);
	bf16_case("-(1+2^-9)", 0xBF80C000u, 0xBF81u, 0xBF80u, 0xBF81u, 0xBF80u);
	bf16_case("largest finite", 0x7F7F0000u, 0x7F7Fu, 0x7F7Fu, 0x7F7Fu,
	    0x7F7Fu);
	bf16_case("tie above the largest finite", 0x7F7F8000u, 0x7F80u,
	    0x7F7Fu, 0x7F7Fu, 0x7F80u);
	bf16_case("negative tie above the largest finite", 0xFF7F8000u,
	    0xFF80u, 0xFF7Fu, 0xFF80u, 0xFF7Fu);
	bf16_case("largest float overflows", 0x7F7FFFFFu, 0x7F80u, 0x7F7Fu,
	    0x7F7Fu, 0x7F80u);
	bf16_case("+inf", 0x7F800000u, 0x7F80u, 0x7F80u, 0x7F80u, 0x7F80u);
	bf16_case("-inf", 0xFF800000u, 0xFF80u, 0xFF80u, 0xFF80u, 0xFF80u);
	bf16_case("quiet NaN", 0x7FC00000u, 0x7FC0u, 0x7FC0u, 0x7FC0u, 0x7FC0u);
	bf16_case("signalling NaN is quieted", 0xFF800001u, 0xFFC0u, 0xFFC0u,
	    0xFFC0u, 0xFFC0u);
	bf16_case("smallest subnormal", 0x00010000u, 0x0001u, 0x0001u, 0x0001u,
	    0x0001u);
	bf16_case("half the smallest subnormal (tie to even)", 0x00008000u,
	    0x0000u, 0x0000u, 0x0000u, 0x0001u);
	bf16_case("negative half the smallest subnormal", 0x80008000u, 0x8000u,
	    0x8000u, 0x8001u, 0x8000u);
	bf16_case("+0.0", 0x00000000u, 0x0000u, 0x0000u, 0x0000u, 0x0000u);
	bf16_case("-0.0", 0x80000000u, 0x8000u, 0x8000u, 0x8000u, 0x8000u);

	/* The numeric conversions the type itself offers, each in one rounding. */
	bits("__nv_bfloat16(int) 67371009", __nv_bfloat16(67371009).__x,
	    0x4C81u);
	bits("__nv_bfloat16(double) 1+2^-8+2^-40",
	    __nv_bfloat16(1.0 + 0x1p-8 + 0x1p-40).__x, 0x3F81u);
	bits("__nv_bfloat16(unsigned) 2", __nv_bfloat16(2u).__x, 0x4000u);
	bits("__nv_bfloat16(double) 1.0", __nv_bfloat16(1.0).__x, 0x3F80u);
	bits("__nv_bfloat16(int) -2", __nv_bfloat16(-2).__x, 0xC000u);
	bits("__nv_bfloat16 -> float",
	    bits_of_float((float)__nv_bfloat16(1.0f)), 0x3F800000u);

	/* Every integer up to 256 is exact in bfloat16. */
	{
		int i, bad = 0, n = 0;

		for (i = 0; i <= 256; i++) {
			unsigned short got = __nv_bfloat16(i).__x;
			unsigned short want =
			    __float2bfloat16((float)i).__x;

			if (got != want && bad++ < 5)
				printf("FAIL __nv_bfloat16(%d): got 0x%04x want 0x%04x\n",
				    i, got, want);
			n++;
		}
		if (bad == 0) {
			cn_pass++;
			printf("ok   every integer from 0 to 256 (%d conversions)\n",
			    n);
		} else {
			cn_fail++;
			printf("FAIL %d of %d integers from 0 to 256 convert wrongly (first 5 above)\n",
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
				unsigned short got = __nv_bfloat16(d).__x;
				unsigned short want =
				    __float2bfloat16((float)d).__x;

				if (got != want && bad++ < 5)
					printf("FAIL __nv_bfloat16(2^%d sign %d): got 0x%04x want 0x%04x\n",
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

	/* __bfloat162float: exact widening. */
	{
		__nv_bfloat16_raw r;

		r.x = 0x3F80u;
		bits("__bfloat162float 1.0",
		    bits_of_float(__bfloat162float(__nv_bfloat16(r))),
		    0x3F800000u);
		r.x = 0x7FC0u;
		bits("__bfloat162float quiet NaN",
		    bits_of_float(__bfloat162float(__nv_bfloat16(r))),
		    0x7FC00000u);
		r.x = 0x0001u;
		bits("__bfloat162float smallest subnormal",
		    bits_of_float(__bfloat162float(__nv_bfloat16(r))),
		    0x00010000u);
	}

	/* Every bfloat16 encoding, widened and narrowed back. */
	{
		int b, bad = 0, n = 0;

		for (b = 0; b < 65536; b++) {
			__nv_bfloat16_raw r;
			unsigned int exp = ((unsigned int)b >> 7) & 0xFFu;
			unsigned short want, back;

			r.x = (unsigned short)b;
			want = (unsigned short)b;
			/* A NaN is quieted on the way back. */
			if (exp == 0xFFu && (b & 0x7Fu) != 0)
				want = (unsigned short)(b | 0x40);
			back = __float2bfloat16(
			    __bfloat162float(__nv_bfloat16(r))).__x;
			if (back != want && bad++ < 5)
				printf("FAIL bf16 round trip 0x%04x: got 0x%04x want 0x%04x\n",
				    b, back, want);
			n++;
		}
		if (bad == 0) {
			cn_pass++;
			printf("ok   every one of the %d bfloat16 encodings, widened and narrowed back\n",
			    n);
		} else {
			cn_fail++;
			printf("FAIL %d of %d bfloat16 encodings do not survive the round trip (first 5 listed above)\n",
			    bad, n);
		}
	}

	/* Every power of two, both signs, in all four modes. */
	{
		int k, s, bad = 0, n = 0;

		for (k = -149; k <= 127; k++) {
			for (s = 0; s < 2; s++) {
				unsigned int fb = pow2_bits(k) |
				    (s ? 0x80000000u : 0u);
				unsigned short sign = s ? 0x8000u : 0u;
				unsigned short wrn, wrz, wrd, wru;
				__nv_bfloat16 b;

				if (k <= -134) {
					wrn = sign;
					wrz = sign;
					wrd = (unsigned short)(sign |
					    (s ? 1u : 0u));
					wru = (unsigned short)(sign |
					    (s ? 0u : 1u));
				} else {
					wrn = wrz = wrd = wru =
					    (unsigned short)(sign |
					    pow2_bf16(k));
				}
				b = __float2bfloat16(float_of_bits(fb));
				if (b.__x != wrn && bad++ < 5)
					printf("FAIL bf16 pow2 k=%d sign=%d rn: got 0x%04x want 0x%04x\n",
					    k, s, b.__x, wrn);
				b = __float2bfloat16_rz(float_of_bits(fb));
				if (b.__x != wrz && bad++ < 5)
					printf("FAIL bf16 pow2 k=%d sign=%d rz: got 0x%04x want 0x%04x\n",
					    k, s, b.__x, wrz);
				b = __float2bfloat16_rd(float_of_bits(fb));
				if (b.__x != wrd && bad++ < 5)
					printf("FAIL bf16 pow2 k=%d sign=%d rd: got 0x%04x want 0x%04x\n",
					    k, s, b.__x, wrd);
				b = __float2bfloat16_ru(float_of_bits(fb));
				if (b.__x != wru && bad++ < 5)
					printf("FAIL bf16 pow2 k=%d sign=%d ru: got 0x%04x want 0x%04x\n",
					    k, s, b.__x, wru);
				n += 4;
			}
		}
		if (bad == 0) {
			cn_pass++;
			printf("ok   every bfloat16 power of two, both signs, four modes (%d conversions)\n",
			    n);
		} else {
			cn_fail++;
			printf("FAIL every bfloat16 power of two: %d of %d conversions wrong (first 5 listed above)\n",
			    bad, n);
		}
	}

	/* The packed pairs. */
	{
		__nv_bfloat16 lo, hi;
		__nv_bfloat162 b2;
		__nv_bfloat162_raw r2;
		float2 f2;

		lo = __float2bfloat16(1.0f);
		hi = __float2bfloat16(-2.0f);
		b2 = __halves2bfloat162(lo, hi);
		bits("__halves2bfloat162 packs low then high",
		    b2.x.__x | (b2.y.__x << 16), 0xC0003F80u);
		b2 = __floats2bfloat162_rn(1.0f, -2.0f);
		bits("__floats2bfloat162_rn packs low then high",
		    b2.x.__x | (b2.y.__x << 16), 0xC0003F80u);
		f2.x = 1.0f;
		f2.y = -2.0f;
		b2 = __float22bfloat162_rn(f2);
		bits("__float22bfloat162_rn packs x low, y high",
		    b2.x.__x | (b2.y.__x << 16), 0xC0003F80u);
		f2 = __bfloat1622float2(b2);
		bits("__bfloat1622float2 x", bits_of_float(f2.x), 0x3F800000u);
		bits("__bfloat1622float2 y", bits_of_float(f2.y), 0xC0000000u);
		bits("__low2float (bfloat162)",
		    bits_of_float(__low2float(b2)), 0x3F800000u);
		bits("__high2float (bfloat162)",
		    bits_of_float(__high2float(b2)), 0xC0000000u);
		bits("__low2bfloat16", __low2bfloat16(b2).__x, 0x3F80u);
		bits("__high2bfloat16", __high2bfloat16(b2).__x, 0xC000u);
		bits("__bfloat162bfloat162",
		    __bfloat162bfloat162(lo).x.__x |
		    (__bfloat162bfloat162(lo).y.__x << 16), 0x3F803F80u);
		/* the raw view is the packed bits: low half in the low 16 */
		r2 = b2;
		bits("__nv_bfloat162_raw conversion", r2.x, 0xC0003F80u);
		{
			__nv_bfloat162 a = __floats2bfloat162_rn(1.0f, 2.0f);
			__nv_bfloat162 b = __floats2bfloat162_rn(3.0f, 4.0f);
			__nv_bfloat162 c;

			c = __lows2bfloat162(a, b);
			bits("__lows2bfloat162 takes the low halves",
			    c.x.__x | (c.y.__x << 16), 0x40403F80u);
			c = __highs2bfloat162(a, b);
			bits("__highs2bfloat162 takes the high halves",
			    c.x.__x | (c.y.__x << 16), 0x40804000u);
		}
	}

	printf("bf16 host: %d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* device */
