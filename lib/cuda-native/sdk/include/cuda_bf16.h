/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_bf16.h> - cuda-native SDK (Track #2433).  The bfloat16 types and
 * intrinsics of the CUDA Math API.  The content lives in the parts under
 * cuda_native/bf16/, so that this header and every part stay small:
 *
 *   types.h     __nv_bfloat16, __nv_bfloat162, the raw views, their layout
 *   soft.h      the software conversions of the host path
 *   convert.h   float to bfloat16 and back, and the halves of a pair
 *   arith.h     add, sub, mul, fma, div, neg, abs and the saturating forms
 *   compare.h   the comparisons, the NaN and infinity tests, max and min
 *
 * The storage and the pair bit moves are the shared ones of
 * cuda_native/base16.h; the API bodies are the shared ones of
 * cuda_native/arith16.h and compare16.h.
 *
 * The opt-out macro of the Math API is honoured:
 * __CUDA_NO_BFLOAT16_CONVERSIONS__ takes the float constructor and the float
 * conversion away from __nv_bfloat16.
 */
#ifndef __CUDA_BF16_H__
#define __CUDA_BF16_H__

#if !defined(__cplusplus)
#error "cuda_bf16.h is C++: compile it as C++ (the types are classes), or keep these types out of C code"
#else

#include "cuda_native/bf16/types.h"
#include "cuda_native/bf16/convert.h"
#include "cuda_native/bf16/arith.h"
#include "cuda_native/bf16/compare.h"

#endif /* __cplusplus */

#endif /* __CUDA_BF16_H__ */
