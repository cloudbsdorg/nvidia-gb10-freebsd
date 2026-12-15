/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/arch.h> - cuda-native SDK (Track #2433).  One question the
 * headers that read <cuda_runtime.h> ask: is this a device compile for an
 * architecture of at least sm_N?
 *
 * clang's CUDA wrapper reads <cuda_runtime.h> with __CUDA_ARCH__ defined as
 * 9999 in a host compile (to make the largest set of device functions
 * visible), and __NVPTX__ is defined there too.  So "__CUDA_ARCH__ >= 900"
 * is true on the host.  CUDA_NATIVE_DEVICE_ARCH_AT_LEAST(N) is false there:
 * it asks for an architecture number from N up to, not including, 9999 (the
 * architecture numbers are three digits: sm_90 is 900, sm_120 is 1200).  It
 * is usable in #if; where __CUDA_ARCH__ is undefined it is false.
 */
#ifndef CUDA_NATIVE_ARCH_H_
#define CUDA_NATIVE_ARCH_H_

#define CUDA_NATIVE_DEVICE_ARCH_AT_LEAST(n) \
    ((__CUDA_ARCH__) >= (n) && (__CUDA_ARCH__) < 9999)

#endif /* CUDA_NATIVE_ARCH_H_ */
