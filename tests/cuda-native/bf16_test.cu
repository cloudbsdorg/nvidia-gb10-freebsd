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

/* ---- arithmetic: one kernel per intrinsic ------------------------------- */
// isa: k_hadd|add\.rn\.bf16
extern "C" __global__ void k_hadd(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hadd(in[0], in[1]);
}

// isa: k_hadd2|add\.rn\.bf16x2
extern "C" __global__ void k_hadd2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hadd2(in[0], in[1]);
}

// PTX has no .sat for bfloat16: the saturating form is binary32 and clamps.
// isa: k_hadd_sat|add\.f32
// isa: k_hadd_sat|cvt\.rn\.bf16\.f32
extern "C" __global__ void k_hadd_sat(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hadd_sat(in[0], in[1]);
}

// isa: k_hadd2_sat|add\.f32
// isa: k_hadd2_sat|cvt\.rn\.bf16\.f32
extern "C" __global__ void k_hadd2_sat(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hadd2_sat(in[0], in[1]);
}

// isa: k_hsub|sub\.rn\.bf16
extern "C" __global__ void k_hsub(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hsub(in[0], in[1]);
}

// isa: k_hsub2|sub\.rn\.bf16x2
extern "C" __global__ void k_hsub2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hsub2(in[0], in[1]);
}

// isa: k_hmul|mul\.rn\.bf16
extern "C" __global__ void k_hmul(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hmul(in[0], in[1]);
}

// isa: k_hmul2|mul\.rn\.bf16x2
extern "C" __global__ void k_hmul2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hmul2(in[0], in[1]);
}

// isa: k_hfma|fma\.rn\.bf16
extern "C" __global__ void k_hfma(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hfma(in[0], in[1], in[2]);
}

// isa: k_hfma2|fma\.rn\.bf16x2
extern "C" __global__ void k_hfma2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hfma2(in[0], in[1], in[2]);
}

/* PTX has no bfloat16 division: the device path divides in binary32 and
 * narrows. */
// isa: k_hdiv|div\.rn\.f32
// isa: k_hdiv|cvt\.rn\.bf16\.f32
// isa-no: k_hdiv|div\.rn\.bf16
extern "C" __global__ void k_hdiv(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hdiv(in[0], in[1]);
}

// isa: k_h2div|div\.rn\.f32
// isa: k_h2div|cvt\.rn\.bf16x2\.f32
extern "C" __global__ void k_h2div(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __h2div(in[0], in[1]);
}

// The C++ operators of the Math API, through the same instructions.
// isa: k_op_add|add\.rn\.bf16
extern "C" __global__ void k_op_add(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = in[0] + in[1];
}

// isa: k_op_mul2|mul\.rn\.bf16x2
extern "C" __global__ void k_op_mul2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = in[0] * in[1];
}

// isa: k_op_div|div\.rn\.f32
// isa: k_op_div|cvt\.rn\.bf16\.f32
extern "C" __global__ void k_op_div(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = in[0] / in[1];
}

// isa: k_op_neg2|xor\.b
extern "C" __global__ void k_op_neg2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = -in[0];
}

// isa: k_op_lt|set\.lt\.bf16
extern "C" __global__ void k_op_lt(const __nv_bfloat16 *in, int *out)
{
	out[0] = in[0] < in[1];
}

// isa: k_op_ne|set\.neu\.bf16
extern "C" __global__ void k_op_ne(const __nv_bfloat16 *in, int *out)
{
	out[0] = in[0] != in[1];
}

// isa: k_op_eq2|set\.eq\.u32\.bf16x2
extern "C" __global__ void k_op_eq2(const __nv_bfloat162 *in, int *out)
{
	out[0] = in[0] == in[1];
}

// isa: k_op_lt2|set\.lt\.u32\.bf16x2
extern "C" __global__ void k_op_lt2(const __nv_bfloat162 *in, int *out)
{
	out[0] = in[0] < in[1];
}

// isa: k_op_inc|add\.rn\.bf16
extern "C" __global__ void k_op_inc(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	__nv_bfloat16 h = in[0];

	out[0] = ++h;
}

// isa: k_op_addeq|add\.rn\.bf16
extern "C" __global__ void k_op_addeq(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	__nv_bfloat16 h = in[0];

	h += in[1];
	out[0] = h;
}

// isa: k_hneg|xor\.b
extern "C" __global__ void k_hneg(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hneg(in[0]);
}

// isa: k_hneg2|xor\.b
extern "C" __global__ void k_hneg2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hneg2(in[0]);
}

// isa: k_habs|and\.b
extern "C" __global__ void k_habs(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __habs(in[0]);
}

// isa: k_habs2|and\.b
extern "C" __global__ void k_habs2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __habs2(in[0]);
}

/* ---- comparisons and max/min -------------------------------------------- */
// isa: k_heq|set\.eq\.bf16\.bf16
extern "C" __global__ void k_heq(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __heq(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hequ|set\.equ\.bf16\.bf16
extern "C" __global__ void k_hequ(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hequ(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hne|set\.ne\.bf16\.bf16
extern "C" __global__ void k_hne(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hne(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hneu|set\.neu\.bf16\.bf16
extern "C" __global__ void k_hneu(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hneu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hlt|set\.lt\.bf16\.bf16
extern "C" __global__ void k_hlt(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hlt(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hltu|set\.ltu\.bf16\.bf16
extern "C" __global__ void k_hltu(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hltu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hgt|set\.gt\.bf16\.bf16
extern "C" __global__ void k_hgt(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hgt(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hgtu|set\.gtu\.bf16\.bf16
extern "C" __global__ void k_hgtu(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hgtu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hle|set\.le\.bf16\.bf16
extern "C" __global__ void k_hle(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hle(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hleu|set\.leu\.bf16\.bf16
extern "C" __global__ void k_hleu(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hleu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hge|set\.ge\.bf16\.bf16
extern "C" __global__ void k_hge(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hge(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hgeu|set\.geu\.bf16\.bf16
extern "C" __global__ void k_hgeu(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hgeu(in[0], in[1]) ? in[0] : in[1];
}

// isa: k_hisnan|set\.nan\.bf16\.bf16
extern "C" __global__ void k_hisnan(const __nv_bfloat16 *in, int *out)
{
	out[0] = __hisnan(in[0]);
}

// isa: k_hisinf|setp\.eq\.b16
extern "C" __global__ void k_hisinf(const __nv_bfloat16 *in, int *out)
{
	out[0] = __hisinf(in[0]);
}

// isa: k_heq2|set\.eq\.u32\.bf16x2
extern "C" __global__ void k_heq2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __heq2(in[0], in[1]);
}

// isa: k_hgt2_mask|set\.gt\.u32\.bf16x2
extern "C" __global__ void k_hgt2_mask(const __nv_bfloat162 *in,
    unsigned int *out)
{
	out[0] = __hgt2_mask(in[0], in[1]);
}

// isa: k_hbeq2|set\.eq\.u32\.bf16x2
extern "C" __global__ void k_hbeq2(const __nv_bfloat162 *in, int *out)
{
	out[0] = __hbeq2(in[0], in[1]);
}

// isa: k_hisnan2|set\.nan\.bf16\.bf16
extern "C" __global__ void k_hisnan2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hisnan2(in[0]);
}

// isa: k_hmax|max\.bf16
extern "C" __global__ void k_hmax(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hmax(in[0], in[1]);
}

// isa: k_hmax2|max\.bf16x2
extern "C" __global__ void k_hmax2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hmax2(in[0], in[1]);
}

// isa: k_hmax_nan|max\.bf16
extern "C" __global__ void k_hmax_nan(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hmax_nan(in[0], in[1]);
}

// isa: k_hmin|min\.bf16
extern "C" __global__ void k_hmin(const __nv_bfloat16 *in,
    __nv_bfloat16 *out)
{
	out[0] = __hmin(in[0], in[1]);
}

// isa: k_hmin2|min\.bf16x2
extern "C" __global__ void k_hmin2(const __nv_bfloat162 *in,
    __nv_bfloat162 *out)
{
	out[0] = __hmin2(in[0], in[1]);
}

#else /* host */

/* ---- host side: bit-exact expectations ---------------------------------- */
#include "check.h"

/* b16: the bfloat16 whose encoding is b. */
static __nv_bfloat16 b16(unsigned int b)
{
	return __nv_bfloat16(__nv_bfloat16_raw{ (unsigned short)b });
}

/* b2x: the pair whose low half is lo and whose high half is hi. */
static __nv_bfloat162 b2x(unsigned int lo, unsigned int hi)
{
	__nv_bfloat162_raw r;

	r.x = lo | (hi << 16);
	return __nv_bfloat162(r);
}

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

	/* ---- arithmetic ----------------------------------------------------- */
	{
		__nv_bfloat16 a = b16(0x3F80u);	/* 1.0 */
		__nv_bfloat16 b = b16(0x4000u);	/* 2.0 */
		__nv_bfloat16 c = b16(0x4040u);	/* 3.0 */
		__nv_bfloat16 zero = b16(0x0000u);
		__nv_bfloat16 big = b16(0x7F7Fu);
		__nv_bfloat16 sub = b16(0x0001u);	/* 2^-133 */
		__nv_bfloat16 nan = b16(0x7FC0u);
		__nv_bfloat16 r;

		bits("__hadd 1+2", __hadd(a, b).__x, 0x4040u);
		bits("__hadd 1+1", __hadd(a, a).__x, 0x4000u);
		bits("__hadd overflow", __hadd(big, big).__x, 0x7F80u);
		bits("__hadd tie to even (1+2^-8)",
		    __hadd(a, b16(0x3B80u)).__x, 0x3F80u);
		bits("__hadd tie to even (1+3*2^-8)",
		    __hadd(a, b16(0x3C40u)).__x, 0x3F82u);
		bits("__hsub 1-2", __hsub(a, b).__x, 0xBF80u);
		bits("__hsub 1-1 is +0.0", __hsub(a, a).__x, 0x0000u);
		bits("__hmul 1*2", __hmul(a, b).__x, 0x4000u);
		bits("__hmul overflow", __hmul(big, b).__x, 0x7F80u);
		bits("__hmul subnormal tie to even", __hmul(sub,
		    b16(0x3F00u)).__x, 0x0000u);
		bits("__hmul subnormal rounds up", __hmul(sub,
		    b16(0x3FC0u)).__x, 0x0002u);
		bits("__hfma 2*3+1", __hfma(b, c, a).__x, 0x40E0u);
		bits("__hfma_rn 2*3+1", __hfma_rn(b, c, a).__x, 0x40E0u);
		bits("__hfma tie to even (1*1+2^-8)",
		    __hfma(a, a, b16(0x3B80u)).__x, 0x3F80u);
		r = __hfma(zero, b16(0x7F80u), a);
		truth("__hfma 0*inf+1 is NaN", __hisnan(r));
		bits("__hdiv 1/2", __hdiv(a, b).__x, 0x3F00u);
		bits("__hdiv 1/3", __hdiv(a, c).__x, 0x3EABu);
		bits("__hdiv 1/0", __hdiv(a, zero).__x, 0x7F80u);
		bits("__hdiv -1/0", __hdiv(b16(0xBF80u), zero).__x, 0xFF80u);
		r = __hdiv(zero, zero);
		truth("__hdiv 0/0 is NaN", __hisnan(r));
		bits("__hdiv subnormal / 2", __hdiv(sub, b).__x, 0x0000u);
		bits("__hdiv 1 / subnormal overflows", __hdiv(a, sub).__x,
		    0x7F80u);
		bits("__hneg 1", __hneg(a).__x, 0xBF80u);
		bits("__hneg +0.0", __hneg(zero).__x, 0x8000u);
		bits("__hneg -0.0", __hneg(b16(0x8000u)).__x, 0x0000u);
		bits("__hneg NaN keeps the payload", __hneg(nan).__x, 0xFFC0u);
		bits("__habs -1", __habs(b16(0xBF80u)).__x, 0x3F80u);
		bits("__habs -0.0", __habs(b16(0x8000u)).__x, 0x0000u);
		bits("__habs -NaN", __habs(b16(0xFFC0u)).__x, 0x7FC0u);
		bits("__hadd_sat 2-1", __hadd_sat(b,
		    b16(0xBF80u)).__x, 0x3F80u);
		bits("__hadd_sat -1-1 flushes to +0.0",
		    __hadd_sat(b16(0xBF80u), b16(0xBF80u)).__x, 0x0000u);
		bits("__hadd_sat NaN flushes to +0.0",
		    __hadd_sat(nan, a).__x, 0x0000u);
		bits("__hsub_sat 0.5-1 flushes to +0.0",
		    __hsub_sat(b16(0x3F00u), a).__x, 0x0000u);
		bits("__hmul_sat 2*2", __hmul_sat(b, b).__x, 0x3F80u);
		bits("__hfma_sat 2*2-3", __hfma_sat(b, b,
		    b16(0x4040u)).__x, 0x3F80u);
		bits("__hfma_sat 2*2-5 flushes to +0.0",
		    __hfma_sat(b, b, b16(0xC0A0u)).__x, 0x0000u);
	}

	/* ---- the pairs ------------------------------------------------------ */
	{
		__nv_bfloat162 p = b2x(0x3F80u, 0x4000u);	/* (1, 2) */
		__nv_bfloat162 q = b2x(0x4040u, 0x4080u);	/* (3, 4) */

		bits("__hadd2 (1,2)+(3,4)",
		    __hadd2(p, q).x.__x | (__hadd2(p, q).y.__x << 16),
		    0x40C04080u);
		bits("__hmul2 (1,2)*(3,4)",
		    __hmul2(p, q).x.__x | (__hmul2(p, q).y.__x << 16),
		    0x41004040u);
		bits("__h2div (1,2)/(3,4)",
		    __h2div(p, q).x.__x | (__h2div(p, q).y.__x << 16),
		    0x3F003EABu);
		bits("__hneg2 (1,2)",
		    __hneg2(p).x.__x | (__hneg2(p).y.__x << 16),
		    0xC000BF80u);
		bits("__habs2 of the negative",
		    __habs2(__hneg2(p)).x.__x |
		    (__habs2(__hneg2(p)).y.__x << 16), 0x40003F80u);
		bits("__hfma2_rn (1,2)*(3,4)+(3,4)",
		    __hfma2_rn(p, q, q).x.__x |
		    (__hfma2_rn(p, q, q).y.__x << 16), 0x414040C0u);
		bits("__hmax2", __hmax2(p, q).x.__x |
		    (__hmax2(p, q).y.__x << 16), 0x40804040u);
		bits("__hmin2", __hmin2(p, q).x.__x |
		    (__hmin2(p, q).y.__x << 16), 0x40003F80u);
		bits("__hadd2_sat clamps to [0,1]",
		    __hadd2_sat(p, q).x.__x |
		    (__hadd2_sat(p, q).y.__x << 16), 0x3F803F80u);

		/* The signed-zero rule of max/min, both operand orders. */
		__nv_bfloat162 zz = b2x(0x0000u, 0x8000u);	/* (+0, -0) */
		__nv_bfloat162 zr = b2x(0x8000u, 0x0000u);	/* (-0, +0) */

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
		__nv_bfloat16 one = b16(0x3F80u), two = b16(0x4000u);
		__nv_bfloat16 nan = b16(0x7FC0u);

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
		bits("__hisinf +inf", (unsigned int)__hisinf(b16(0x7F80u)), 1u);
		bits("__hisinf -inf", (unsigned int)(-__hisinf(b16(0xFF80u))),
		    1u);
		bits("__hisinf 1", (unsigned int)__hisinf(one), 0u);
	}

	/* ---- the pair comparisons ------------------------------------------- */
	{
		__nv_bfloat162 p = b2x(0x3F80u, 0x4000u);	/* (1, 2) */
		__nv_bfloat162 q = b2x(0x4040u, 0x4080u);	/* (3, 4) */
		__nv_bfloat162 n = b2x(0x7FC0u, 0x3F80u);	/* (NaN, 1) */
		__nv_bfloat162 m = b2x(0x4000u, 0x4000u);	/* (2, 2) */

		bits("__heq2 p,p", __heq2(p, p).x.__x |
		    (__heq2(p, p).y.__x << 16), 0x3F803F80u);
		bits("__hgt2_mask q>p", __hgt2_mask(q, p), 0xFFFFFFFFu);
		bits("__hgt2_mask p>q", __hgt2_mask(p, q), 0x00000000u);
		truth("__hbeq2 p,p", __hbeq2(p, p));
		truth("__hbeq2 p,q is false", !__hbeq2(p, q));
		bits("__hisnan2 (NaN,1)", __hisnan2(n).x.__x |
		    (__hisnan2(n).y.__x << 16), 0x00003F80u);
		bits("__hmax2 with a NaN lane", __hmax2(n, m).x.__x |
		    (__hmax2(n, m).y.__x << 16), 0x40004000u);
		bits("__hmax2_nan with a NaN lane", __hmax2_nan(n, m).x.__x |
		    (__hmax2_nan(n, m).y.__x << 16), 0x40007FC0u);
		bits("__hmin2 with a NaN lane", __hmin2(n, m).x.__x |
		    (__hmin2(n, m).y.__x << 16), 0x3F804000u);
	}

	/* ---- max and min ---------------------------------------------------- */
	{
		__nv_bfloat16 one = b16(0x3F80u), two = b16(0x4000u);
		__nv_bfloat16 nan = b16(0x7FC0u);

		bits("__hmax 1,2", __hmax(one, two).__x, 0x4000u);
		bits("__hmax NaN,1 returns the number",
		    __hmax(nan, one).__x, 0x3F80u);
		bits("__hmax 1,NaN returns the number",
		    __hmax(one, nan).__x, 0x3F80u);
		bits("__hmax NaN,NaN is the canonical NaN",
		    __hmax(nan, nan).__x, 0x7FC0u);
		bits("__hmax_nan NaN,1 is the canonical NaN",
		    __hmax_nan(nan, one).__x, 0x7FC0u);
		bits("__hmin 1,2", __hmin(one, two).__x, 0x3F80u);
		bits("__hmin NaN,2 returns the number",
		    __hmin(nan, two).__x, 0x4000u);
		bits("__hmin_nan NaN,2 is the canonical NaN",
		    __hmin_nan(nan, two).__x, 0x7FC0u);

		/* max selects +0 and min selects -0 when the two are equal
		 * zeros, in either operand order, and the _nan forms too. */
		__nv_bfloat16 pz = b16(0x0000u), nz = b16(0x8000u);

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
		__nv_bfloat16 one = b16(0x3F80u), two = b16(0x4000u);
		__nv_bfloat16 x, y;

		bits("operator+ 1+2", (one + two).__x, 0x4040u);
		bits("operator- 2-1", (two - one).__x, 0x3F80u);
		bits("operator* 1*2", (one * two).__x, 0x4000u);
		bits("operator/ 1/2", (one / two).__x, 0x3F00u);
		bits("unary + returns the value", (+one).__x, 0x3F80u);
		bits("unary - negates", (-one).__x, 0xBF80u);
		x = one;
		x += two;
		bits("operator+= 1+2", x.__x, 0x4040u);
		x -= two;
		bits("operator-= 3-2", x.__x, 0x3F80u);
		x *= two;
		bits("operator*= 1*2", x.__x, 0x4000u);
		x /= two;
		bits("operator/= 2/2", x.__x, 0x3F80u);
		x = one;
		y = x++;
		bits("postfix ++ returns the old value", y.__x, 0x3F80u);
		bits("postfix ++ leaves 2", x.__x, 0x4000u);
		y = ++x;
		bits("prefix ++ returns 3", y.__x, 0x4040u);
		bits("prefix ++ leaves 3", x.__x, 0x4040u);
		y = x--;
		bits("postfix -- returns the old value", y.__x, 0x4040u);
		bits("postfix -- leaves 2", x.__x, 0x4000u);
		y = --x;
		bits("prefix -- returns 1", y.__x, 0x3F80u);
		truth("operator== 1,1", one == one);
		truth("operator== 1,2 is false", !(one == two));
		truth("operator!= 1,2", one != two);
		truth("operator< 1,2", one < two);
		truth("operator<= 1,1", one <= one);
		truth("operator> 2,1", two > one);
		truth("operator>= 1,1", one >= one);

		/* == is ordered (false for a NaN), != is unordered (true). */
		__nv_bfloat16 nan = b16(0x7FC0u);

		truth("operator== NaN,NaN is false", !(nan == nan));
		truth("operator!= NaN,NaN is true", nan != nan);
		truth("operator< NaN,1 is false", !(nan < one));
		truth("operator>= NaN,1 is false", !(nan >= one));
	}

	/* ---- the C++ operators of a pair ------------------------------------ */
	{
		__nv_bfloat162 p = b2x(0x3F80u, 0x4000u);	/* (1, 2) */
		__nv_bfloat162 q = b2x(0x4040u, 0x4080u);	/* (3, 4) */
		__nv_bfloat162 m = b2x(0x3F80u, 0x4080u);	/* (1, 4) */
		__nv_bfloat162 x;

		bits("operator+ pair", pair_bits((p + q).x.__x,
		    (p + q).y.__x), 0x40C04080u);
		bits("operator- pair", pair_bits((q - p).x.__x,
		    (q - p).y.__x), 0x40004000u);
		bits("operator* pair", pair_bits((p * q).x.__x,
		    (p * q).y.__x), 0x41004040u);
		bits("operator/ pair", pair_bits((p / q).x.__x,
		    (p / q).y.__x), 0x3F003EABu);
		bits("unary + pair", pair_bits((+p).x.__x, (+p).y.__x),
		    0x40003F80u);
		bits("unary - pair", pair_bits((-p).x.__x, (-p).y.__x),
		    0xC000BF80u);
		x = p;
		x += q;
		bits("operator+= pair", pair_bits(x.x.__x, x.y.__x),
		    0x40C04080u);
		x = q;
		x -= p;
		bits("operator-= pair", pair_bits(x.x.__x, x.y.__x),
		    0x40004000u);
		x = p;
		x *= q;
		bits("operator*= pair", pair_bits(x.x.__x, x.y.__x),
		    0x41004040u);
		x = p;
		x /= q;
		bits("operator/= pair", pair_bits(x.x.__x, x.y.__x),
		    0x3F003EABu);
		x = p;
		__nv_bfloat162 old = x++;
		bits("pair postfix ++ returns (1,2)", pair_bits(old.x.__x,
		    old.y.__x), 0x40003F80u);
		bits("pair postfix ++ leaves (2,3)", pair_bits(x.x.__x,
		    x.y.__x), 0x40404000u);
		old = ++x;
		bits("pair prefix ++ returns (3,4)", pair_bits(old.x.__x,
		    old.y.__x), 0x40804040u);
		old = x--;
		bits("pair postfix -- returns (3,4)", pair_bits(old.x.__x,
		    old.y.__x), 0x40804040u);
		bits("pair postfix -- leaves (2,3)", pair_bits(x.x.__x,
		    x.y.__x), 0x40404000u);
		old = --x;
		bits("pair prefix -- returns (1,2)", pair_bits(old.x.__x,
		    old.y.__x), 0x40003F80u);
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
		__nv_bfloat162 nn = b2x(0x7FC0u, 0x7FC0u);	/* (NaN, NaN) */
		__nv_bfloat162 nm = b2x(0x7FC0u, 0x3F80u);	/* (NaN, 1) */

		truth("pair != NaN,NaN is true", nn != nn);
		truth("pair == NaN,NaN is false", !(nn == nn));
		truth("pair < (NaN,NaN),(1,2) is false", !(nn < p));
		truth("pair >= (NaN,NaN),(1,2) is false", !(nn >= p));
		truth("pair != (NaN,1),(NaN,1) is false", !(nm != nm));
	}

	printf("bf16 host: %d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* device */
