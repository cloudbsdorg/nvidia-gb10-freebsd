/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/bf16/operators.h> - cuda-native SDK (Track #2433).  The C++
 * operators of __nv_bfloat16 and __nv_bfloat162, under the opt-out macros of
 * the CUDA Math API: __CUDA_NO_BFLOAT16_OPERATORS__ takes the scalar
 * operators away and __CUDA_NO_BFLOAT162_OPERATORS__ the pair ones.  The
 * operator bodies are the shared ones of cuda_native/operators16.h.
 */
#ifndef CUDA_NATIVE_BF16_OPERATORS_H_
#define CUDA_NATIVE_BF16_OPERATORS_H_

#include "arith.h"
#include "compare.h"
#include "cuda_native/operators16.h"

#if !defined(__CUDA_NO_BFLOAT16_OPERATORS__)
CUDA_NATIVE_SCALAR_OPERATORS(__nv_bfloat16, cuda_native::bf16::BF16_ONE)
#endif

#if !defined(__CUDA_NO_BFLOAT162_OPERATORS__)
CUDA_NATIVE_PAIR_OPERATORS(__nv_bfloat162, cuda_native::bf16::BF16_PAIR_ONE)
#endif

#endif /* CUDA_NATIVE_BF16_OPERATORS_H_ */
