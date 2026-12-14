/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp16/compare.h> - cuda-native SDK (Track #2433).  The
 * comparisons, the NaN and infinity tests and the max/min functions of
 * __half and __half2, under the names the CUDA Math API gives them.
 *
 * The device path is the half comparison instruction from sm_53
 * (set.eq.f16.f16 and friends, set.eq.u32.f16x2 for a pair mask,
 * set.nan.f16.f16 for the NaN test) and max/min.f16[x2] from sm_80 (the
 * half-precision min and max instructions need sm_80).  Below those arches
 * the device path, and the host path, compare the binary32 values; the
 * ordered forms are false for a NaN and the unordered forms are true, as the
 * Math API documents.  The canonical NaN is F16_CANONICAL_NAN (0x7E00).  The
 * helpers are the shared ones of cuda_native/compare_helpers16.h.
 */
#ifndef CUDA_NATIVE_FP16_COMPARE_H_
#define CUDA_NATIVE_FP16_COMPARE_H_

#include "convert.h"
#include "cuda_native/compare_helpers16.h"
#include "cuda_native/compare16.h"

namespace cuda_native {
namespace fp16 {

CUDA_NATIVE_IS_INF(__half, F16_INF_BITS)

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 530
CUDA_NATIVE_COMPARE_DEVICE(__half, __half_raw, __half2, __half2_raw, "f16",
    F16_CANONICAL_NAN)
#else
CUDA_NATIVE_COMPARE_HOST(__half, __half2, __half2float, F16_INF_BITS,
    F16_CANONICAL_NAN)
#endif

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
CUDA_NATIVE_MAXMIN_DEVICE(__half, __half_raw, __half2, __half2_raw, "f16",
    F16_CANONICAL_NAN)
#else
CUDA_NATIVE_MAXMIN_HOST(__half, __half2, F16_CANONICAL_NAN, __half2float)
#endif

CUDA_NATIVE_IS_NAN_MASK(__half2)

} /* namespace fp16 */
} /* namespace cuda_native */

CUDA_NATIVE_COMPARE_API(cuda_native::fp16, __half, __half2,
    cuda_native::fp16::F16_PAIR_ONE)

#endif /* CUDA_NATIVE_FP16_COMPARE_H_ */
