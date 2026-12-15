/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_fp8.h> - cuda-native SDK (Track #2433).  The 8-bit floating-point
 * types and conversions of the CUDA Math API: the E4M3 and E5M2 formats, as
 * single values, pairs and quads.  The content lives in the parts under
 * cuda_native/fp8/, so that this header and every part stay small:
 *
 *   types.h     the enums, the storage types, the description of each format
 *   soft.h      the exact software conversions (the host path)
 *   convert.h   the __nv_cvt_* functions, with the PTX forms from sm_89
 *   classes.h   __nv_fp8_e4m3, __nv_fp8_e5m2 and their x2 and x4 types
 *   e8m0.h      __nv_cvt_e8m0_to_bf16raw, the E8M0 block scale
 *
 * Subset: the types, the constructors and the __nv_cvt_* functions above.
 * The arithmetic and comparison operators the real header does not have
 * either (fp8 is a storage format) are not here.
 */
#ifndef __CUDA_FP8_H__
#define __CUDA_FP8_H__

#if !defined(__cplusplus)
#error "cuda_fp8.h is C++: compile it as C++ (the types are classes), or keep these types out of C code"
#else

#include "cuda_native/fp8/types.h"
#include "cuda_native/fp8/soft.h"
#include "cuda_native/fp8/convert.h"
#include "cuda_native/fp8/classes.h"
#include "cuda_native/fp8/e8m0.h"

#endif /* __cplusplus */

#endif /* __CUDA_FP8_H__ */
