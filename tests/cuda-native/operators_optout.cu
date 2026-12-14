/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <operators_optout.cu> - cuda-native SDK (Track #2433).  One expression per
 * operator opt-out macro, selected by OPS_HALF, OPS_HALF2, OPS_BF16 or
 * OPS_BF162.  The suite compiles it twice per selector:
 *
 *   negative: -DOPS_<sel> and its own macro
 *             (__CUDA_NO_HALF_OPERATORS__, __CUDA_NO_HALF2_OPERATORS__,
 *             __CUDA_NO_BFLOAT16_OPERATORS__ or __CUDA_NO_BFLOAT162_OPERATORS__)
 *             must refuse that one expression, exactly once;
 *   positive: -DOPS_<sel> and the other three macros must compile, so the
 *             refusal is that one macro and not a broken header.
 *
 * Every compile also takes both -D__CUDA_NO_HALF_CONVERSIONS__ and
 * -D__CUDA_NO_BFLOAT16_CONVERSIONS__, so no implicit float conversion is
 * left to stand in for an operator.  A bare compile without a selector, or
 * without those two flags, stops with one of the #error lines below instead
 * of passing.
 */
#include <cuda_fp16.h>
#include <cuda_bf16.h>

#if !defined(OPS_HALF) && !defined(OPS_HALF2) && !defined(OPS_BF16) && \
    !defined(OPS_BF162)
#error "define one of OPS_HALF, OPS_HALF2, OPS_BF16, OPS_BF162"
#endif

#if !defined(__CUDA_NO_HALF_CONVERSIONS__) || \
    !defined(__CUDA_NO_BFLOAT16_CONVERSIONS__)
#error "build with -D__CUDA_NO_HALF_CONVERSIONS__ -D__CUDA_NO_BFLOAT16_CONVERSIONS__"
#endif

extern "C" __global__ void ops(__half a, __half b, __half2 p, __half2 q,
    __nv_bfloat16 c, __nv_bfloat16 d, __nv_bfloat162 r, __nv_bfloat162 s)
{
#if defined(OPS_HALF)
	__half h = a + b;
	(void)h;
#elif defined(OPS_HALF2)
	__half2 h2 = p * q;
	(void)h2;
#elif defined(OPS_BF16)
	__nv_bfloat16 x = c + d;
	(void)x;
#elif defined(OPS_BF162)
	__nv_bfloat162 x2 = r * s;
	(void)x2;
#endif
}
