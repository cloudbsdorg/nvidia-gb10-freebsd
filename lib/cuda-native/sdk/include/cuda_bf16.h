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
 *   operators.h the C++ operators, and their opt-out macros
 *
 * The storage and the pair bit moves are the shared ones of
 * cuda_native/base16.h; the API bodies are the shared ones of
 * cuda_native/arith16.h, compare16.h and operators16.h.
 *
 * The opt-out macros of the Math API are honoured:
 * __CUDA_NO_BFLOAT16_CONVERSIONS__ takes the float constructor and the float
 * conversion away from __nv_bfloat16, __CUDA_NO_BFLOAT16_OPERATORS__ takes
 * the scalar operators away and __CUDA_NO_BFLOAT162_OPERATORS__ the pair
 * ones.  With a scalar macro defined, call __hadd, __hsub, __hmul, __hdiv,
 * __hneg, __heq, __hne, __hlt, __hle, __hgt and __hge.  With a pair macro
 * defined, call __hadd2, __hsub2, __hmul2, __h2div, __hneg2, __hbeq2 and
 * __hbneu2 for == and !=, and __hblt2, __hble2, __hbgt2 and __hbge2 for the
 * ordered comparisons (each returns the both-lanes boolean).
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
#include "cuda_native/bf16/operators.h"

#endif /* __cplusplus */

#endif /* __CUDA_BF16_H__ */
