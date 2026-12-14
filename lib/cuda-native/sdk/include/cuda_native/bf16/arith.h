/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/bf16/arith.h> - cuda-native SDK (Track #2433).  The arithmetic
 * of __nv_bfloat16 and __nv_bfloat162, under the names the CUDA Math API
 * gives it.
 *
 * The device path uses the bfloat16 instruction where the target has it:
 * fma.rn.bf16[x2] from sm_80, add/sub/mul.rn.bf16[x2] from sm_90.  Below
 * those arches the device path evaluates in binary32 and narrows with the
 * conversion of convert.h, which itself falls back to software below sm_80;
 * PTX has no bfloat16 division, so division always goes through binary32.
 * PTX also has no .sat forms for bfloat16 (the .sat modifier belongs to the
 * half forms only), so the saturating add/sub/mul/fma always evaluate in
 * binary32 and clamp.  The host path is the same binary32 evaluation.
 *
 * The saturating forms clamp the result to [0.0, 1.0] and flush a NaN result
 * to +0.0, as the CUDA Math API documents.  The helpers are the shared ones
 * of cuda_native/arith_helpers16.h.
 */
#ifndef CUDA_NATIVE_BF16_ARITH_H_
#define CUDA_NATIVE_BF16_ARITH_H_

#include "convert.h"
#include "cuda_native/arith16.h"
#include "cuda_native/arith_helpers16.h"

namespace cuda_native {
namespace bf16 {

CUDA_NATIVE_ARITH_HOST_SAT(__nv_bfloat16, __nv_bfloat162, __float2bfloat16,
    BF16_ONE)

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 900
CUDA_NATIVE_ARITH_ADDSUB_PTX(__nv_bfloat16, __nv_bfloat16_raw, __nv_bfloat162,
    __nv_bfloat162_raw, "bf16")
CUDA_NATIVE_ARITH_SAT_ADDSUB_FLOAT(__nv_bfloat16, __nv_bfloat162,
    __bfloat162float)
#else
CUDA_NATIVE_ARITH_HOST_ADDSUB(__nv_bfloat16, __nv_bfloat162,
    __bfloat162float, __float2bfloat16, __floats2bfloat162_rn)
#endif

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
CUDA_NATIVE_ARITH_FMA_PTX(__nv_bfloat16, __nv_bfloat16_raw, __nv_bfloat162,
    __nv_bfloat162_raw, "bf16")
CUDA_NATIVE_ARITH_SAT_FMA_FLOAT(__nv_bfloat16, __nv_bfloat162,
    __bfloat162float)
#else
CUDA_NATIVE_ARITH_HOST_FMA(__nv_bfloat16, __nv_bfloat162, __bfloat162float,
    __float2bfloat16, __floats2bfloat162_rn)
#endif

#if defined(__CUDA_ARCH__)
CUDA_NATIVE_ARITH_DIV_FLOAT(__nv_bfloat16, __nv_bfloat162,
    __bfloat162float, __float2bfloat16, __floats2bfloat162_rn)
#else
CUDA_NATIVE_ARITH_HOST_DIV(__nv_bfloat16, __nv_bfloat162, __bfloat162float,
    __float2bfloat16, __floats2bfloat162_rn)
#endif

CUDA_NATIVE_ARITH_NEGABS(__nv_bfloat16, __nv_bfloat16_raw, __nv_bfloat162,
    __nv_bfloat162_raw)

} /* namespace bf16 */
} /* namespace cuda_native */

CUDA_NATIVE_ARITH_API(cuda_native::bf16, __nv_bfloat16, __nv_bfloat162)

#endif /* CUDA_NATIVE_BF16_ARITH_H_ */
