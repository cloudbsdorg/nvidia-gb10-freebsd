/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/fp16/operators.h> - cuda-native SDK (Track #2433).  The C++
 * operators of __half and __half2, under the opt-out macros of the CUDA Math
 * API: __CUDA_NO_HALF_OPERATORS__ takes the scalar operators away and
 * __CUDA_NO_HALF2_OPERATORS__ the pair ones.  The operator bodies are the
 * shared ones of cuda_native/operators16.h.
 */
#ifndef CUDA_NATIVE_FP16_OPERATORS_H_
#define CUDA_NATIVE_FP16_OPERATORS_H_

#include "arith.h"
#include "compare.h"
#include "cuda_native/operators16.h"

#if !defined(__CUDA_NO_HALF_OPERATORS__)
CUDA_NATIVE_SCALAR_OPERATORS(__half, cuda_native::fp16::F16_ONE)
#endif

#if !defined(__CUDA_NO_HALF2_OPERATORS__)
CUDA_NATIVE_PAIR_OPERATORS(__half2, cuda_native::fp16::F16_PAIR_ONE)
#endif

#endif /* CUDA_NATIVE_FP16_OPERATORS_H_ */
