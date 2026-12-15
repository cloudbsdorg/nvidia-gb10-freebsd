// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// half_alias_test.cu - cuda-native SDK test input (Track #2433): the names
// ggml-cuda uses for the half and bfloat16 types, half, half2, nv_bfloat16
// and nv_bfloat162, and make_half2.
//
// Host side: main() checks that each name is the very type of its
// double-underscore form and that make_half2 puts its first argument in the
// low lane.  Device side: make_half2 packs two halves into one 32-bit
// register (the "// isa:" line).

#include <stdio.h>

#include <cuda_bf16.h>
#include <cuda_fp16.h>

#include "check.h"

/* The names are the types, not new types: a function overloaded on one is
 * overloaded on the other. */
template <class A, class B> struct same_type { static const bool value = false; };
template <class A> struct same_type<A, A> { static const bool value = true; };

static_assert(same_type<half, __half>::value, "half is __half");
static_assert(same_type<half2, __half2>::value, "half2 is __half2");
static_assert(same_type<nv_bfloat16, __nv_bfloat16>::value,
    "nv_bfloat16 is __nv_bfloat16");
static_assert(same_type<nv_bfloat162, __nv_bfloat162>::value,
    "nv_bfloat162 is __nv_bfloat162");
static_assert(same_type<decltype(make_half2(half(), half())), __half2>::value,
    "make_half2 returns a __half2");

#if defined(__CUDA_ARCH__)

// isa: k_make_half2|mov\.b32 %[a-z]+[0-9]+, [{]
extern "C" __global__ void k_make_half2(const __half *in, __half2 *out)
{
	out[0] = make_half2(in[0], in[1]);
}

// isa: k_make_half2_float|cvt\.rn\.f16\.f32
extern "C" __global__ void k_make_half2_float(const float *in, __half2 *out)
{
	out[0] = make_half2(in[0], in[1]);
}

#else /* host */

static unsigned int word(__half2 p)
{
	__half2_raw raw = p;

	return raw.x;
}

static unsigned int word(__nv_bfloat162 p)
{
	__nv_bfloat162_raw raw = p;

	return raw.x;
}

static void make_half2_lanes(void)
{
	half lo = __float2half(1.0f);	/* 0x3C00 */
	half hi = __float2half(-2.0f);	/* 0xC000 */

	bits("make_half2 puts the first argument low and the second high",
	    word(make_half2(lo, hi)), pair_bits(0x3C00u, 0xC000u));
}

static void make_half2_converted(void)
{
	/* ggml-cuda passes floats and ints; the half constructors take them. */
	bits("make_half2 of floats 0.5 and 4.0", word(make_half2(0.5f, 4.0f)),
	    pair_bits(0x3800u, 0x4400u));
	bits("make_half2 of ints 3 and 7", word(make_half2(3, 7)),
	    pair_bits(0x4200u, 0x4700u));
}

static void make_half2_edges(void)
{
	bits("make_half2 keeps a NaN low and minus infinity high",
	    word(make_half2(float_of_bits(0x7FC00000u), float_of_bits(0xFF800000u))),
	    pair_bits(0x7E00u, 0xFC00u));
	bits("make_half2 keeps minus zero low and plus zero high",
	    word(make_half2(float_of_bits(0x80000000u), 0.0f)),
	    pair_bits(0x8000u, 0x0000u));
}

static void names_are_usable(void)
{
	half2 a = make_half2(1.0f, 2.0f);
	nv_bfloat16 b = __float2bfloat16(1.0f);
	nv_bfloat162 pair = __floats2bfloat162_rn(1.0f, 2.0f);
	__nv_bfloat16_raw braw = b;

	bits("half2 holds the pair make_half2 made", word(a),
	    pair_bits(0x3C00u, 0x4000u));
	bits("nv_bfloat16 holds 1.0", braw.x, 0x3F80u);
	bits("nv_bfloat162 holds 1.0 low and 2.0 high", word(pair),
	    pair_bits(0x3F80u, 0x4000u));
}

int main(void)
{
	make_half2_lanes();
	make_half2_converted();
	make_half2_edges();
	names_are_usable();
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* __CUDA_ARCH__ */
