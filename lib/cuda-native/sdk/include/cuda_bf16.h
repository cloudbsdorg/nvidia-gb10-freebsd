/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_bf16.h> - cuda-native SDK (Track #2433).  The bfloat16 types and
 * intrinsics of the CUDA Math API.  The content lives in the parts under
 * cuda_native/bf16/, so that this header and every part stay small:
 *
 *   types.h    __nv_bfloat16, __nv_bfloat162, the raw views, their layout
 *   soft.h     the software conversions of the host path
 *   convert.h  float to bfloat16 and back, and the halves of a pair
 *
 * The storage and the pair bit moves are the shared ones of
 * cuda_native/base16.h.
 *
 * The opt-out macros of the Math API are honoured:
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

#endif /* __cplusplus */

#endif /* __CUDA_BF16_H__ */
