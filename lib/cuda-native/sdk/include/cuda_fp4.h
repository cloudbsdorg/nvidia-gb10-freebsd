/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_fp4.h> - cuda-native SDK (Track #2433).  The 4-bit floating-point
 * type and conversions of the CUDA Math API: the E2M1 format, as single
 * values, pairs and quads.  The content lives in the parts under
 * cuda_native/fp4/, so that this header and every part stay small:
 *
 *   types.h     the enum, the storage types, the constants of the format
 *   soft.h      the exact software conversions, in four rounding modes
 *   convert.h   the __nv_cvt_* functions, with the PTX forms where they exist
 *   classes.h   __nv_fp4_e2m1, __nv_fp4x2_e2m1 and __nv_fp4x4_e2m1
 *
 * Subset: the types, the constructors and the __nv_cvt_* functions above.
 * The stochastic-rounding conversions are not provided.
 */
#ifndef __CUDA_FP4_H__
#define __CUDA_FP4_H__

#if !defined(__cplusplus)
#error "cuda_fp4.h is C++: compile it as C++ (the types are classes), or keep these types out of C code"
#else

#include "cuda_native/fp4/types.h"
#include "cuda_native/fp4/soft.h"
#include "cuda_native/fp4/convert.h"
#include "cuda_native/fp4/classes.h"

#endif /* __cplusplus */

#endif /* __CUDA_FP4_H__ */
