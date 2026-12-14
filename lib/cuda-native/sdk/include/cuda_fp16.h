/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_fp16.h> - cuda-native SDK (Track #2433).  The half precision types
 * and intrinsics of the CUDA Math API.  The content lives in the parts
 * under cuda_native/fp16/, so that this header and every part stay small:
 *
 *   types.h    __half, __half2, __half_raw, __half2_raw and their layout
 *   soft.h     the software conversions of the host path
 *   convert.h  float to half and back, and the halves of a pair
 *
 * The storage and the pair bit moves are the shared ones of
 * cuda_native/base16.h.
 *
 * The opt-out macros of the Math API are honoured: __CUDA_NO_HALF_CONVERSIONS__
 * takes the float constructor and the float conversion away from __half.
 */
#ifndef __CUDA_FP16_H__
#define __CUDA_FP16_H__

#if !defined(__cplusplus)
#error "cuda_fp16.h is C++: compile it as C++ (the types are classes), or keep these types out of C code"
#else

#include "cuda_native/fp16/types.h"
#include "cuda_native/fp16/convert.h"

#endif /* __cplusplus */

#endif /* __CUDA_FP16_H__ */
