/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/bf16/compare.h> - cuda-native SDK (Track #2433).  The
 * comparisons, the NaN and infinity tests and the max/min functions of
 * __nv_bfloat16 and __nv_bfloat162, under the names the CUDA Math API gives
 * them.
 *
 * The device path uses set.eq.bf16.bf16 and friends, set.eq.u32.bf16x2 for a
 * pair mask and set.nan.bf16.bf16 from sm_90 (the bfloat16 comparison
 * instructions need sm_90), and max/min.bf16[x2] from sm_80.  Below those
 * arches, and on the host, the same functions compare the binary32 values
 * and test the encoding's bits; the ordered forms are false for a NaN and
 * the unordered forms are true, as the Math API documents.  The canonical NaN
 * is BF16_CANONICAL_NAN (0x7FC0).  The helpers are the shared ones of
 * cuda_native/compare_helpers16.h.
 */
#ifndef CUDA_NATIVE_BF16_COMPARE_H_
#define CUDA_NATIVE_BF16_COMPARE_H_

#include "convert.h"
#include "cuda_native/compare_helpers16.h"
#include "cuda_native/compare16.h"

namespace cuda_native {
namespace bf16 {

CUDA_NATIVE_IS_INF(__nv_bfloat16, BF16_INF_BITS)

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 900
CUDA_NATIVE_COMPARE_DEVICE(__nv_bfloat16, __nv_bfloat16_raw, __nv_bfloat162,
    __nv_bfloat162_raw, "bf16", BF16_CANONICAL_NAN)
#else
CUDA_NATIVE_COMPARE_HOST(__nv_bfloat16, __nv_bfloat162, __bfloat162float,
    BF16_INF_BITS, BF16_CANONICAL_NAN)
#endif

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800
CUDA_NATIVE_MAXMIN_DEVICE(__nv_bfloat16, __nv_bfloat16_raw, __nv_bfloat162,
    __nv_bfloat162_raw, "bf16", BF16_CANONICAL_NAN)
#else
CUDA_NATIVE_MAXMIN_HOST(__nv_bfloat16, __nv_bfloat162, BF16_CANONICAL_NAN,
    __bfloat162float)
#endif

CUDA_NATIVE_IS_NAN_MASK(__nv_bfloat162)

} /* namespace bf16 */
} /* namespace cuda_native */

CUDA_NATIVE_COMPARE_API(cuda_native::bf16, __nv_bfloat16, __nv_bfloat162,
    cuda_native::bf16::BF16_PAIR_ONE)

#endif /* CUDA_NATIVE_BF16_COMPARE_H_ */
