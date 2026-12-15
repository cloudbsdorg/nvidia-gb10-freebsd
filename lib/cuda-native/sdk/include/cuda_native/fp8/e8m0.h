/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp8/e8m0.h> - cuda-native SDK (Track #2433).  The E8M0
 * scale of the CUDA Math API: eight exponent bits, no sign and no mantissa,
 * the block scale of the microscaling formats.  The value of the code x is
 * 2^(x - 127), and the code 255 is NaN.
 *
 * __nv_cvt_e8m0_to_bf16raw gives the raw bits of the bfloat16 of that value.
 * A bfloat16 has the exponent of a binary32, so the code is the exponent
 * field and the mantissa is zero; the only codes that are not that are 0,
 * 2^-127, which is a bfloat16 subnormal (the top mantissa bit), and 255, the
 * canonical NaN.  The function is plain integer code on the host and on
 * every device architecture; no instruction is used.
 */
#ifndef CUDA_NATIVE_FP8_E8M0_H_
#define CUDA_NATIVE_FP8_E8M0_H_

#include "cuda_bf16.h"
#include "types.h"

namespace cuda_native {
namespace fp8 {

/* The code that is NaN, and the bfloat16 raw bits of the canonical NaN. */
static const unsigned int E8M0_NAN_CODE = 0xFFu;
static const unsigned int BF16_NAN_BITS = 0x7FFFu;
/* The raw bits of 2^-127, the bfloat16 subnormal with the top mantissa bit. */
static const unsigned int BF16_TWO_POW_M127_BITS = 0x0040u;
/* The first bit of the exponent field of a bfloat16 (seven mantissa bits). */
static const unsigned int BF16_EXPONENT_SHIFT = 7u;

} /* namespace fp8 */
} /* namespace cuda_native */

/* Converts an E8M0 scale to the raw bits of a bfloat16. */
__host__ __device__ __forceinline__ __nv_bfloat16_raw
__nv_cvt_e8m0_to_bf16raw(const __nv_fp8_storage_t x)
{
	__nv_bfloat16_raw r;
	const unsigned int code = x;

	if (code == cuda_native::fp8::E8M0_NAN_CODE)
		r.x = (unsigned short)cuda_native::fp8::BF16_NAN_BITS;
	else if (code == 0u)
		r.x = (unsigned short)cuda_native::fp8::BF16_TWO_POW_M127_BITS;
	else
		r.x = (unsigned short)(code <<
		    cuda_native::fp8::BF16_EXPONENT_SHIFT);
	return r;
}

#endif /* CUDA_NATIVE_FP8_E8M0_H_ */
