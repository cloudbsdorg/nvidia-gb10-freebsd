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

/* ---- arithmetic: one kernel per intrinsic ------------------------------- */
// isa: k_hadd|add\.rn\.f16
extern "C" __global__ void k_hadd(const __half *in, __half *out)
{
	out[0] = __hadd(in[0], in[1]);
}

// isa: k_hadd2|add\.rn\.f16x2
extern "C" __global__ void k_hadd2(const __half2 *in, __half2 *out)
{
	out[0] = __hadd2(in[0], in[1]);
}

// isa: k_hadd_sat|add\.rn\.sat\.f16
extern "C" __global__ void k_hadd_sat(const __half *in, __half *out)
{
	out[0] = __hadd_sat(in[0], in[1]);
}

// isa: k_hadd2_sat|add\.rn\.sat\.f16x2
extern "C" __global__ void k_hadd2_sat(const __half2 *in, __half2 *out)
{
	out[0] = __hadd2_sat(in[0], in[1]);
}

// isa: k_hsub|sub\.rn\.f16
extern "C" __global__ void k_hsub(const __half *in, __half *out)
{
	out[0] = __hsub(in[0], in[1]);
}

// isa: k_hsub2|sub\.rn\.f16x2
extern "C" __global__ void k_hsub2(const __half2 *in, __half2 *out)
{
	out[0] = __hsub2(in[0], in[1]);
}

// isa: k_hmul|mul\.rn\.f16
extern "C" __global__ void k_hmul(const __half *in, __half *out)
{
	out[0] = __hmul(in[0], in[1]);
}

// isa: k_hmul2|mul\.rn\.f16x2
extern "C" __global__ void k_hmul2(const __half2 *in, __half2 *out)
{
	out[0] = __hmul2(in[0], in[1]);
}

// isa: k_hfma|fma\.rn\.f16
extern "C" __global__ void k_hfma(const __half *in, __half *out)
{
	out[0] = __hfma(in[0], in[1], in[2]);
}

// isa: k_hfma2|fma\.rn\.f16x2
extern "C" __global__ void k_hfma2(const __half2 *in, __half2 *out)
{
	out[0] = __hfma2(in[0], in[1], in[2]);
}

// PTX has no half division: both forms go through binary32.
// isa: k_hdiv|div\.rn\.f32
// isa-no: k_hdiv|div\.rn\.f16
extern "C" __global__ void k_hdiv(const __half *in, __half *out)
{
	out[0] = __hdiv(in[0], in[1]);
}

// isa: k_h2div|div\.rn\.f32
// isa-no: k_h2div|div\.rn\.f16
extern "C" __global__ void k_h2div(const __half2 *in, __half2 *out)
{
	out[0] = __h2div(in[0], in[1]);
}

// The C++ operators of the Math API, through the same instructions.
// isa: k_op_add|add\.rn\.f16
extern "C" __global__ void k_op_add(const __half *in, __half *out)
{
	out[0] = in[0] + in[1];
}

// isa: k_op_mul2|mul\.rn\.f16x2
extern "C" __global__ void k_op_mul2(const __half2 *in, __half2 *out)
{
	out[0] = in[0] * in[1];
}

// isa: k_op_div|div\.rn\.f32
extern "C" __global__ void k_op_div(const __half *in, __half *out)
{
	out[0] = in[0] / in[1];
}

// isa: k_op_neg2|xor\.b
extern "C" __global__ void k_op_neg2(const __half2 *in, __half2 *out)
{
	out[0] = -in[0];
}

// isa: k_op_lt|set\.lt\.f16
extern "C" __global__ void k_op_lt(const __half *in, int *out)
{
	out[0] = in[0] < in[1];
}

// isa: k_op_ne|set\.neu\.f16
extern "C" __global__ void k_op_ne(const __half *in, int *out)
{
	out[0] = in[0] != in[1];
}

// isa: k_op_eq2|set\.eq\.u32\.f16x2
extern "C" __global__ void k_op_eq2(const __half2 *in, int *out)
{
	out[0] = in[0] == in[1];
}

// isa: k_op_lt2|set\.lt\.u32\.f16x2
extern "C" __global__ void k_op_lt2(const __half2 *in, int *out)
{
	out[0] = in[0] < in[1];
}

// isa: k_op_inc|add\.rn\.f16
extern "C" __global__ void k_op_inc(const __half *in, __half *out)
{
	__half h = in[0];

	out[0] = ++h;
}

// isa: k_op_addeq|add\.rn\.f16
extern "C" __global__ void k_op_addeq(const __half *in, __half *out)
{
	__half h = in[0];

	h += in[1];
	out[0] = h;
}

// isa: k_hneg|xor\.b
extern "C" __global__ void k_hneg(const __half *in, __half *out)
{
	out[0] = __hneg(in[0]);
}

// isa: k_hneg2|xor\.b
extern "C" __global__ void k_hneg2(const __half2 *in, __half2 *out)
{
	out[0] = __hneg2(in[0]);
}

// isa: k_habs|and\.b
extern "C" __global__ void k_habs(const __half *in, __half *out)
{
	out[0] = __habs(in[0]);
}

// isa: k_habs2|and\.b
extern "C" __global__ void k_habs2(const __half2 *in, __half2 *out)
{
	out[0] = __habs2(in[0]);
}

/* ---- comparisons and max/min -------------------------------------------- */
// isa: k_heq|set\.eq\.f16\.f16
extern "C" __global__ void k_heq(const __half *in, __half *out)
{
	out[0] = __heq(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hequ|set\.equ\.f16\.f16
extern "C" __global__ void k_hequ(const __half *in, __half *out)
{
	out[0] = __hequ(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hne|set\.ne\.f16\.f16
extern "C" __global__ void k_hne(const __half *in, __half *out)
{
	out[0] = __hne(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hneu|set\.neu\.f16\.f16
extern "C" __global__ void k_hneu(const __half *in, __half *out)
{
	out[0] = __hneu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hlt|set\.lt\.f16\.f16
extern "C" __global__ void k_hlt(const __half *in, __half *out)
{
	out[0] = __hlt(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hltu|set\.ltu\.f16\.f16
extern "C" __global__ void k_hltu(const __half *in, __half *out)
{
	out[0] = __hltu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hgt|set\.gt\.f16\.f16
extern "C" __global__ void k_hgt(const __half *in, __half *out)
{
	out[0] = __hgt(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hgtu|set\.gtu\.f16\.f16
extern "C" __global__ void k_hgtu(const __half *in, __half *out)
{
	out[0] = __hgtu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hle|set\.le\.f16\.f16
extern "C" __global__ void k_hle(const __half *in, __half *out)
{
	out[0] = __hle(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hleu|set\.leu\.f16\.f16
extern "C" __global__ void k_hleu(const __half *in, __half *out)
{
	out[0] = __hleu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hge|set\.ge\.f16\.f16
extern "C" __global__ void k_hge(const __half *in, __half *out)
{
	out[0] = __hge(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hgeu|set\.geu\.f16\.f16
extern "C" __global__ void k_hgeu(const __half *in, __half *out)
{
	out[0] = __hgeu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hisnan|set\.nan\.f16\.f16
extern "C" __global__ void k_hisnan(const __half *in, int *out)
{
	out[0] = __hisnan(in[0]);
}

// isa: k_hisinf|setp\.eq\.b16
extern "C" __global__ void k_hisinf(const __half *in, int *out)
{
	out[0] = __hisinf(in[0]);
}

// isa: k_heq2|set\.eq\.u32\.f16x2
extern "C" __global__ void k_heq2(const __half2 *in, __half2 *out)
{
	out[0] = __heq2(in[0], in[1]);
}

// isa: k_hgt2_mask|set\.gt\.u32\.f16x2
extern "C" __global__ void k_hgt2_mask(const __half2 *in, unsigned int *out)
{
	out[0] = __hgt2_mask(in[0], in[1]);
}

// isa: k_hbeq2|set\.eq\.u32\.f16x2
extern "C" __global__ void k_hbeq2(const __half2 *in, int *out)
{
	out[0] = __hbeq2(in[0], in[1]);
}

// isa: k_hisnan2|set\.nan\.f16\.f16
extern "C" __global__ void k_hisnan2(const __half2 *in, __half2 *out)
{
	out[0] = __hisnan2(in[0]);
}

// isa: k_hmax|max\.f16
extern "C" __global__ void k_hmax(const __half *in, __half *out)
{
	out[0] = __hmax(in[0], in[1]);
}

// isa: k_hmax2|max\.f16x2
extern "C" __global__ void k_hmax2(const __half2 *in, __half2 *out)
{
	out[0] = __hmax2(in[0], in[1]);
}

// isa: k_hmax_nan|max\.f16
extern "C" __global__ void k_hmax_nan(const __half *in, __half *out)
{
	out[0] = __hmax_nan(in[0], in[1]);
}

// isa: k_hmin|min\.f16
extern "C" __global__ void k_hmin(const __half *in, __half *out)
{
	out[0] = __hmin(in[0], in[1]);
}

// isa: k_hmin2|min\.f16x2
extern "C" __global__ void k_hmin2(const __half2 *in, __half2 *out)
{
	out[0] = __hmin2(in[0], in[1]);
}

#else /* host */

/* ---- host side: bit-exact expectations ---------------------------------- */
#include "check.h"

/* h16: the half whose encoding is b. */
static __half h16(unsigned int b)
{
	return __half(__half_raw{ (unsigned short)b });
}

/* h2x: the pair whose low half is lo and whose high half is hi. */
static __half2 h2x(unsigned int lo, unsigned int hi)
{
	__half2_raw r;

	r.x = lo | (hi << 16);
	return __half2(r);
}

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

	/* ---- arithmetic ----------------------------------------------------- */
	{
		__half a = h16(0x3C00u);	/* 1.0 */
		__half b = h16(0x4000u);	/* 2.0 */
		__half c = h16(0x4200u);	/* 3.0 */
		__half zero = h16(0x0000u);
		__half big = h16(0x7BFFu);	/* 65504 */
		__half sub = h16(0x0001u);	/* 2^-24 */
		__half nan = h16(0x7E00u);
		__half r;

		bits("__hadd 1+2", __hadd(a, b).__x, 0x4200u);
		bits("__hadd 1+1", __hadd(a, a).__x, 0x4000u);
		bits("__hadd overflow", __hadd(big, big).__x, 0x7C00u);
		bits("__hadd tie to even (1+2^-11)",
		    __hadd(a, h16(0x1000u)).__x, 0x3C00u);
		bits("__hadd tie to even (1+3*2^-11)",
		    __hadd(a, h16(0x1600u)).__x, 0x3C02u);
		bits("__hsub 1-2", __hsub(a, b).__x, 0xBC00u);
		bits("__hsub 1-1 is +0.0", __hsub(a, a).__x, 0x0000u);
		bits("__hmul 1*2", __hmul(a, b).__x, 0x4000u);
		bits("__hmul overflow", __hmul(big, b).__x, 0x7C00u);
		bits("__hmul subnormal tie to even", __hmul(sub,
		    h16(0x3800u)).__x, 0x0000u);
		bits("__hmul subnormal rounds up", __hmul(sub,
		    h16(0x3E00u)).__x, 0x0002u);
		bits("__hfma 2*3+1", __hfma(b, c, a).__x, 0x4700u);
		bits("__hfma_rn 2*3+1", __hfma_rn(b, c, a).__x, 0x4700u);
		bits("__hfma tie to even (1*1+2^-11)",
		    __hfma(a, a, h16(0x1000u)).__x, 0x3C00u);
		r = __hfma(zero, h16(0x7C00u), a);
		truth("__hfma 0*inf+1 is NaN", __hisnan(r));
		bits("__hdiv 1/2", __hdiv(a, b).__x, 0x3800u);
		bits("__hdiv 1/3", __hdiv(a, c).__x, 0x3555u);
		bits("__hdiv 1/0", __hdiv(a, zero).__x, 0x7C00u);
		bits("__hdiv -1/0", __hdiv(h16(0xBC00u), zero).__x, 0xFC00u);
		r = __hdiv(zero, zero);
		truth("__hdiv 0/0 is NaN", __hisnan(r));
		bits("__hdiv subnormal / 2", __hdiv(sub, b).__x, 0x0000u);
		bits("__hdiv 1 / subnormal overflows", __hdiv(a, sub).__x,
		    0x7C00u);
		bits("__hneg 1", __hneg(a).__x, 0xBC00u);
		bits("__hneg +0.0", __hneg(zero).__x, 0x8000u);
		bits("__hneg -0.0", __hneg(h16(0x8000u)).__x, 0x0000u);
		bits("__hneg NaN keeps the payload", __hneg(nan).__x, 0xFE00u);
		bits("__habs -1", __habs(h16(0xBC00u)).__x, 0x3C00u);
		bits("__habs -0.0", __habs(h16(0x8000u)).__x, 0x0000u);
		bits("__habs -NaN", __habs(h16(0xFE00u)).__x, 0x7E00u);
		bits("__hadd_sat 2-1", __hadd_sat(b,
		    h16(0xBC00u)).__x, 0x3C00u);
		bits("__hadd_sat -1-1 flushes to +0.0",
		    __hadd_sat(h16(0xBC00u), h16(0xBC00u)).__x, 0x0000u);
		bits("__hadd_sat NaN flushes to +0.0",
		    __hadd_sat(nan, a).__x, 0x0000u);
		bits("__hsub_sat 0.5-1 flushes to +0.0",
		    __hsub_sat(h16(0x3800u), a).__x, 0x0000u);
		bits("__hmul_sat 2*2", __hmul_sat(b, b).__x, 0x3C00u);
		bits("__hfma_sat 2*2-3", __hfma_sat(b, b,
		    h16(0x4200u)).__x, 0x3C00u);
		bits("__hfma_sat 2*2-5 flushes to +0.0",
		    __hfma_sat(b, b, h16(0xC500u)).__x, 0x0000u);
	}

	/* ---- the pairs ------------------------------------------------------ */
	{
		__half2 p = h2x(0x3C00u, 0x4000u);	/* (1, 2) */
		__half2 q = h2x(0x4200u, 0x4400u);	/* (3, 4) */

		bits("__hadd2 (1,2)+(3,4)",
		    __hadd2(p, q).x.__x | (__hadd2(p, q).y.__x << 16),
		    0x46004400u);
		bits("__hmul2 (1,2)*(3,4)",
		    __hmul2(p, q).x.__x | (__hmul2(p, q).y.__x << 16),
		    0x48004200u);
		bits("__h2div (1,2)/(3,4)",
		    __h2div(p, q).x.__x | (__h2div(p, q).y.__x << 16),
		    0x38003555u);
		bits("__hneg2 (1,2)",
		    __hneg2(p).x.__x | (__hneg2(p).y.__x << 16),
		    0xC000BC00u);
		bits("__habs2 of the negative",
		    __habs2(__hneg2(p)).x.__x |
		    (__habs2(__hneg2(p)).y.__x << 16), 0x40003C00u);
		bits("__hfma2_rn (1,2)*(3,4)+(3,4)",
		    __hfma2_rn(p, q, q).x.__x |
		    (__hfma2_rn(p, q, q).y.__x << 16), 0x4A004600u);
		bits("__hmax2", __hmax2(p, q).x.__x |
		    (__hmax2(p, q).y.__x << 16), 0x44004200u);
		bits("__hmin2", __hmin2(p, q).x.__x |
		    (__hmin2(p, q).y.__x << 16), 0x40003C00u);
		bits("__hadd2_sat clamps to [0,1]",
		    __hadd2_sat(p, q).x.__x |
		    (__hadd2_sat(p, q).y.__x << 16), 0x3C003C00u);

		/* The signed-zero rule of max/min, both operand orders. */
		__half2 zz = h2x(0x0000u, 0x8000u);	/* (+0, -0) */
		__half2 zr = h2x(0x8000u, 0x0000u);	/* (-0, +0) */

		bits("__hmax2 (+0,-0) is (+0,+0)",
		    __hmax2(zz, zr).x.__x |
		    (__hmax2(zz, zr).y.__x << 16), 0x00000000u);
		bits("__hmax2_nan (+0,-0) is (+0,+0)",
		    __hmax2_nan(zz, zr).x.__x |
		    (__hmax2_nan(zz, zr).y.__x << 16), 0x00000000u);
		bits("__hmin2 (+0,-0) is (-0,-0)",
		    __hmin2(zz, zr).x.__x |
		    (__hmin2(zz, zr).y.__x << 16), 0x80008000u);
		bits("__hmin2_nan (+0,-0) is (-0,-0)",
		    __hmin2_nan(zz, zr).x.__x |
		    (__hmin2_nan(zz, zr).y.__x << 16), 0x80008000u);
	}

	/* ---- comparisons ---------------------------------------------------- */
	{
		__half one = h16(0x3C00u), two = h16(0x4000u);
		__half nan = h16(0x7E00u);

		truth("__heq 1,1", __heq(one, one));
		truth("__heq NaN,1 is false", !__heq(nan, one));
		truth("__hne 1,2", __hne(one, two));
		truth("__hne NaN,1 is false", !__hne(nan, one));
		truth("__hequ NaN,1 is true", __hequ(nan, one));
		truth("__hneu NaN,1 is true", __hneu(nan, one));
		truth("__hlt 1,2", __hlt(one, two));
		truth("__hltu NaN,2 is true", __hltu(nan, two));
		truth("__hgt 2,1", __hgt(two, one));
		truth("__hgtu NaN,1 is true", __hgtu(nan, one));
		truth("__hle 1,1", __hle(one, one));
		truth("__hleu NaN,1 is true", __hleu(nan, one));
		truth("__hge 1,1", __hge(one, one));
		truth("__hgeu NaN,1 is true", __hgeu(nan, one));
		truth("__hisnan of a NaN", __hisnan(nan));
		truth("__hisnan of 1 is false", !__hisnan(one));
		bits("__hisinf +inf", (unsigned int)__hisinf(h16(0x7C00u)), 1u);
		bits("__hisinf -inf", (unsigned int)(-__hisinf(h16(0xFC00u))),
		    1u);
		bits("__hisinf 1", (unsigned int)__hisinf(one), 0u);
	}

	/* ---- the pair comparisons ------------------------------------------- */
	{
		__half2 p = h2x(0x3C00u, 0x4000u);	/* (1, 2) */
		__half2 q = h2x(0x4200u, 0x4400u);	/* (3, 4) */
		__half2 n = h2x(0x7E00u, 0x3C00u);	/* (NaN, 1) */
		__half2 m = h2x(0x4000u, 0x4000u);	/* (2, 2) */

		bits("__heq2 p,p", __heq2(p, p).x.__x |
		    (__heq2(p, p).y.__x << 16), 0x3C003C00u);
		bits("__hgt2_mask q>p", __hgt2_mask(q, p), 0xFFFFFFFFu);
		bits("__hgt2_mask p>q", __hgt2_mask(p, q), 0x00000000u);
		truth("__hbeq2 p,p", __hbeq2(p, p));
		truth("__hbeq2 p,q is false", !__hbeq2(p, q));
		bits("__hisnan2 (NaN,1)", __hisnan2(n).x.__x |
		    (__hisnan2(n).y.__x << 16), 0x00003C00u);
		bits("__hmax2 with a NaN lane", __hmax2(n, m).x.__x |
		    (__hmax2(n, m).y.__x << 16), 0x40004000u);
		bits("__hmax2_nan with a NaN lane", __hmax2_nan(n, m).x.__x |
		    (__hmax2_nan(n, m).y.__x << 16), 0x40007E00u);
		bits("__hmin2 with a NaN lane", __hmin2(n, m).x.__x |
		    (__hmin2(n, m).y.__x << 16), 0x3C004000u);
	}

	/* ---- max and min ---------------------------------------------------- */
	{
		__half one = h16(0x3C00u), two = h16(0x4000u);
		__half nan = h16(0x7E00u);

		bits("__hmax 1,2", __hmax(one, two).__x, 0x4000u);
		bits("__hmax NaN,1 returns the number",
		    __hmax(nan, one).__x, 0x3C00u);
		bits("__hmax 1,NaN returns the number",
		    __hmax(one, nan).__x, 0x3C00u);
		bits("__hmax NaN,NaN is the canonical NaN",
		    __hmax(nan, nan).__x, 0x7E00u);
		bits("__hmax_nan NaN,1 is the canonical NaN",
		    __hmax_nan(nan, one).__x, 0x7E00u);
		bits("__hmin 1,2", __hmin(one, two).__x, 0x3C00u);
		bits("__hmin NaN,2 returns the number",
		    __hmin(nan, two).__x, 0x4000u);
		bits("__hmin_nan NaN,2 is the canonical NaN",
		    __hmin_nan(nan, two).__x, 0x7E00u);

		/* max selects +0 and min selects -0 when the two are equal
		 * zeros, in either operand order, and the _nan forms too. */
		__half pz = h16(0x0000u), nz = h16(0x8000u);

		bits("__hmax +0,-0 is +0", __hmax(pz, nz).__x, 0x0000u);
		bits("__hmax -0,+0 is +0", __hmax(nz, pz).__x, 0x0000u);
		bits("__hmax -0,-0 is -0", __hmax(nz, nz).__x, 0x8000u);
		bits("__hmax_nan +0,-0 is +0", __hmax_nan(pz, nz).__x,
		    0x0000u);
		bits("__hmax_nan -0,+0 is +0", __hmax_nan(nz, pz).__x,
		    0x0000u);
		bits("__hmin +0,-0 is -0", __hmin(pz, nz).__x, 0x8000u);
		bits("__hmin -0,+0 is -0", __hmin(nz, pz).__x, 0x8000u);
		bits("__hmin +0,+0 is +0", __hmin(pz, pz).__x, 0x0000u);
		bits("__hmin_nan +0,-0 is -0", __hmin_nan(pz, nz).__x,
		    0x8000u);
		bits("__hmin_nan -0,+0 is -0", __hmin_nan(nz, pz).__x,
		    0x8000u);
	}

	/* ---- the C++ operators ---------------------------------------------- */
	{
		__half one = h16(0x3C00u), two = h16(0x4000u);
		__half x, y;

		bits("operator+ 1+2", (one + two).__x, 0x4200u);
		bits("operator- 2-1", (two - one).__x, 0x3C00u);
		bits("operator* 1*2", (one * two).__x, 0x4000u);
		bits("operator/ 1/2", (one / two).__x, 0x3800u);
		bits("unary + returns the value", (+one).__x, 0x3C00u);
		bits("unary - negates", (-one).__x, 0xBC00u);
		x = one;
		x += two;
		bits("operator+= 1+2", x.__x, 0x4200u);
		x -= two;
		bits("operator-= 3-2", x.__x, 0x3C00u);
		x *= two;
		bits("operator*= 1*2", x.__x, 0x4000u);
		x /= two;
		bits("operator/= 2/2", x.__x, 0x3C00u);
		x = one;
		y = x++;
		bits("postfix ++ returns the old value", y.__x, 0x3C00u);
		bits("postfix ++ leaves 2", x.__x, 0x4000u);
		y = ++x;
		bits("prefix ++ returns 3", y.__x, 0x4200u);
		bits("prefix ++ leaves 3", x.__x, 0x4200u);
		y = x--;
		bits("postfix -- returns the old value", y.__x, 0x4200u);
		bits("postfix -- leaves 2", x.__x, 0x4000u);
		y = --x;
		bits("prefix -- returns 1", y.__x, 0x3C00u);
		truth("operator== 1,1", one == one);
		truth("operator== 1,2 is false", !(one == two));
		truth("operator!= 1,2", one != two);
		truth("operator< 1,2", one < two);
		truth("operator<= 1,1", one <= one);
		truth("operator> 2,1", two > one);
		truth("operator>= 1,1", one >= one);

		/* == is ordered (false for a NaN), != is unordered (true). */
		__half nan = h16(0x7E00u);

		truth("operator== NaN,NaN is false", !(nan == nan));
		truth("operator!= NaN,NaN is true", nan != nan);
		truth("operator< NaN,1 is false", !(nan < one));
		truth("operator>= NaN,1 is false", !(nan >= one));
	}

	/* ---- the C++ operators of a pair ------------------------------------ */
	{
		__half2 p = h2x(0x3C00u, 0x4000u);	/* (1, 2) */
		__half2 q = h2x(0x4200u, 0x4400u);	/* (3, 4) */
		__half2 m = h2x(0x3C00u, 0x4400u);	/* (1, 4) */
		__half2 x;

		bits("operator+ pair", pair_bits((p + q).x.__x,
		    (p + q).y.__x), 0x46004400u);
		bits("operator- pair", pair_bits((q - p).x.__x,
		    (q - p).y.__x), 0x40004000u);
		bits("operator* pair", pair_bits((p * q).x.__x,
		    (p * q).y.__x), 0x48004200u);
		bits("operator/ pair", pair_bits((p / q).x.__x,
		    (p / q).y.__x), 0x38003555u);
		bits("unary + pair", pair_bits((+p).x.__x, (+p).y.__x),
		    0x40003C00u);
		bits("unary - pair", pair_bits((-p).x.__x, (-p).y.__x),
		    0xC000BC00u);
		x = p;
		x += q;
		bits("operator+= pair", pair_bits(x.x.__x, x.y.__x),
		    0x46004400u);
		x = q;
		x -= p;
		bits("operator-= pair", pair_bits(x.x.__x, x.y.__x),
		    0x40004000u);
		x = p;
		x *= q;
		bits("operator*= pair", pair_bits(x.x.__x, x.y.__x),
		    0x48004200u);
		x = p;
		x /= q;
		bits("operator/= pair", pair_bits(x.x.__x, x.y.__x),
		    0x38003555u);
		x = p;
		__half2 old = x++;
		bits("pair postfix ++ returns (1,2)", pair_bits(old.x.__x,
		    old.y.__x), 0x40003C00u);
		bits("pair postfix ++ leaves (2,3)", pair_bits(x.x.__x,
		    x.y.__x), 0x42004000u);
		old = ++x;
		bits("pair prefix ++ returns (3,4)", pair_bits(old.x.__x,
		    old.y.__x), 0x44004200u);
		old = x--;
		bits("pair postfix -- returns (3,4)", pair_bits(old.x.__x,
		    old.y.__x), 0x44004200u);
		bits("pair postfix -- leaves (2,3)", pair_bits(x.x.__x,
		    x.y.__x), 0x42004000u);
		old = --x;
		bits("pair prefix -- returns (1,2)", pair_bits(old.x.__x,
		    old.y.__x), 0x40003C00u);
		truth("operator< pair p,q", p < q);
		truth("operator<= pair p,p", p <= p);
		truth("operator> pair q,p", q > p);
		truth("operator>= pair p,p", p >= p);
		truth("operator< pair mixed is false", !(p < m));
		truth("operator<= pair mixed is false", !(q <= m));
		truth("operator== pair p,p", p == p);
		truth("operator== pair p,q is false", !(p == q));
		truth("operator!= pair p,q", p != q);
		/* One lane equal: == is false and != is false too. */
		truth("operator== pair mixed is false", !(p == m));
		truth("operator!= pair mixed is false", !(p != m));

		/* The unordered half of the pair semantics. */
		__half2 nn = h2x(0x7E00u, 0x7E00u);	/* (NaN, NaN) */
		__half2 nm = h2x(0x7E00u, 0x3C00u);	/* (NaN, 1) */

		truth("pair != NaN,NaN is true", nn != nn);
		truth("pair == NaN,NaN is false", !(nn == nn));
		truth("pair < (NaN,NaN),(1,2) is false", !(nn < p));
		truth("pair >= (NaN,NaN),(1,2) is false", !(nn >= p));
		truth("pair != (NaN,1),(NaN,1) is false", !(nm != nm));
	}

	printf("fp16 host: %d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* device */
