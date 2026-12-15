// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// e8m0_test.cu - cuda-native SDK test input (Track #2433):
// __nv_cvt_e8m0_to_bf16raw of cuda_fp8.h, the conversion of an E8M0 scale
// (the block scale of the microscaling formats: eight exponent bits, no sign,
// no mantissa) to the raw bits of a bfloat16.
//
// The Math API reference defines the format: the value of the code x is
// 2^(x - 127), and the code 255 is NaN.  The reference here is built apart
// from the header: the binary32 2^(x - 127) from ldexpf, whose top sixteen
// bits are the bfloat16 (a power of two has no mantissa bits to lose), so
// that code 0, 2^-127, is the bfloat16 subnormal and not zero.
//
// Host side: all 256 codes.  Device side: a kernel that converts, which must
// compile for the device ("// isa:" lines name no instruction: the path is
// plain integer code below sm_100).

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <cuda_fp8.h>
#include <cuda_bf16.h>

#include "check.h"

/* The type the function returns and the one it takes, as the reference has them. */
static_assert(sizeof(__nv_bfloat16_raw) == 2, "a raw bfloat16 is two bytes");

// isa: k_e8m0|st\.global\.
extern "C" __global__ void k_e8m0(const unsigned char *in, unsigned short *out)
{
	out[threadIdx.x] = __nv_cvt_e8m0_to_bf16raw(in[threadIdx.x]).x;
}

#if !defined(__CUDA_ARCH__)

/* The code of NaN in E8M0, and the bfloat16 raw bits the reference gives it. */
static const unsigned int e8m0_nan = 255;
static const unsigned int bf16_nan = 0x7FFF;
/* The exponent bias of E8M0. */
static const int e8m0_bias = 127;
/* The number of codes of an 8-bit format. */
static const unsigned int codes = 256;

static unsigned int reference_bits(unsigned int code)
{
	if (code == e8m0_nan)
		return bf16_nan;
	return bits_of_float(ldexpf(1.0f, (int)code - e8m0_bias)) >> 16;
}

static void every_code(void)
{
	unsigned int wrong = 0;
	unsigned int first = 0;

	for (unsigned int code = 0; code < codes; code++) {
		__nv_bfloat16_raw r = __nv_cvt_e8m0_to_bf16raw(
		    (__nv_fp8_storage_t)code);

		if (r.x != reference_bits(code)) {
			if (wrong == 0)
				first = code;
			wrong++;
		}
	}
	bits("every one of the 256 codes converts to the reference bits "
	    "(the first wrong code, 0 if none)", first, 0u);
	bits("the number of wrong codes", wrong, 0u);
}

static void landmarks(void)
{
	bits("code 127 is 2^0, the bfloat16 1.0 (0x3F80)",
	    __nv_cvt_e8m0_to_bf16raw(127).x, 0x3F80u);
	bits("code 128 is 2^1, 2.0 (0x4000)",
	    __nv_cvt_e8m0_to_bf16raw(128).x, 0x4000u);
	bits("code 126 is 2^-1, 0.5 (0x3F00)",
	    __nv_cvt_e8m0_to_bf16raw(126).x, 0x3F00u);
	bits("code 1 is 2^-126, the smallest normal bfloat16 (0x0080)",
	    __nv_cvt_e8m0_to_bf16raw(1).x, 0x0080u);
	bits("code 0 is 2^-127, a bfloat16 subnormal and not zero (0x0040)",
	    __nv_cvt_e8m0_to_bf16raw(0).x, 0x0040u);
	bits("code 254 is 2^127 (0x7F00)",
	    __nv_cvt_e8m0_to_bf16raw(254).x, 0x7F00u);
	bits("code 255 is NaN (0x7FFF)",
	    __nv_cvt_e8m0_to_bf16raw(255).x, 0x7FFFu);
}

/* ggml-cuda converts the raw bits to a bfloat16 and then to a float. */
static void as_float(void)
{
	__nv_bfloat16 e = __nv_cvt_e8m0_to_bf16raw(129);

	truth("the raw result converts to a bfloat16 whose float is 4.0",
	    __bfloat162float(e) == 4.0f);
}

int main(void)
{
	every_code();
	landmarks();
	as_float();
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* !__CUDA_ARCH__ */
