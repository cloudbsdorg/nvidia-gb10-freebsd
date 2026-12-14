/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp16/arith.h> - cuda-native SDK (Track #2433).  The arithmetic
 * of __half and __half2, under the names the CUDA Math API gives it.
 *
 * The device path is the half instruction the name says: add.rn.f16[x2],
 * sub.rn.f16[x2], mul.rn.f16[x2], fma.rn.f16[x2] and their .sat forms from
 * sm_53; neg and abs are the sign bit's xor and and.  PTX has no half
 * division, so division goes through binary32 (div.rn.f32 and cvt).  Below
 * sm_53 the device path takes the binary32 form too.  The host path
 * evaluates the operation in binary32 and rounds once to binary16.  Addition,
 * subtraction and multiplication of two binary16 values are exact in
 * binary32, so that path is the correctly rounded binary16 result.  The fused
 * multiply-add and the division go through the binary32 operation (fmaf and
 * /), which can differ from a true binary16 operation in a rare value
 * adjacent to a rounding midpoint; the device path is the exact one.
 *
 * The saturating forms clamp the result to [0.0, 1.0] and flush a NaN result
 * to +0.0, as the CUDA Math API documents.  The helpers are the shared ones
 * of cuda_native/arith_helpers16.h.
 */
#ifndef CUDA_NATIVE_FP16_ARITH_H_
#define CUDA_NATIVE_FP16_ARITH_H_

#include "convert.h"
#include "cuda_native/arith16.h"
#include "cuda_native/arith_helpers16.h"

namespace cuda_native {
namespace fp16 {

CUDA_NATIVE_ARITH_HOST_SAT(__half, __half2, __float2half, F16_ONE)

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 530
CUDA_NATIVE_ARITH_ADDSUB(__half, __half_raw, __half2, __half2_raw, "f16")
CUDA_NATIVE_ARITH_FMA(__half, __half_raw, __half2, __half2_raw, "f16")
CUDA_NATIVE_ARITH_DIV_FLOAT(__half, __half2, __half2float, __float2half,
    __floats2half2_rn)
#else
CUDA_NATIVE_ARITH_HOST_ADDSUB(__half, __half2, __half2float, __float2half,
    __floats2half2_rn)
CUDA_NATIVE_ARITH_HOST_FMA(__half, __half2, __half2float, __float2half,
    __floats2half2_rn)
CUDA_NATIVE_ARITH_HOST_DIV(__half, __half2, __half2float, __float2half,
    __floats2half2_rn)
#endif

CUDA_NATIVE_ARITH_NEGABS(__half, __half_raw, __half2, __half2_raw)

} /* namespace fp16 */
} /* namespace cuda_native */

CUDA_NATIVE_ARITH_API(cuda_native::fp16, __half, __half2)

#endif /* CUDA_NATIVE_FP16_ARITH_H_ */
