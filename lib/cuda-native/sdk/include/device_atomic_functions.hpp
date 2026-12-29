/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <device_atomic_functions.hpp> - cuda-native SDK.  The user-facing atomicAdd
 * overloads.  CUDA defines atomicAdd at device scope: it is atomic with respect
 * to every thread of the device, which is what atom.gpu.add is.  (clang's
 * __iAtomicAdd, __uAtomicAdd and __fAtomicAdd lower to the system-scope form,
 * atom.sys, which is stronger and slower: the overloads here use clang's scoped
 * atomic builtin with the device scope instead.)  atomicOr is the same: the
 * old value comes back, the new one is the bitwise or, at device scope.  The
 * other atomics arrive in a later release.
 */
#ifndef CUDA_NATIVE_DEVICE_ATOMIC_FUNCTIONS_HPP_
#define CUDA_NATIVE_DEVICE_ATOMIC_FUNCTIONS_HPP_

#if defined(__cplusplus) && defined(__CUDACC__)

static __inline__ __device__ int
atomicAdd(int *address, int val)
{
	return __scoped_atomic_fetch_add(address, val, __ATOMIC_RELAXED, __MEMORY_SCOPE_DEVICE);
}

static __inline__ __device__ unsigned int
atomicAdd(unsigned int *address, unsigned int val)
{
	return __scoped_atomic_fetch_add(address, val, __ATOMIC_RELAXED, __MEMORY_SCOPE_DEVICE);
}

static __inline__ __device__ float
atomicAdd(float *address, float val)
{
	return __scoped_atomic_fetch_add(address, val, __ATOMIC_RELAXED, __MEMORY_SCOPE_DEVICE);
}

static __inline__ __device__ int
atomicOr(int *address, int val)
{
	return __scoped_atomic_fetch_or(address, val, __ATOMIC_RELAXED, __MEMORY_SCOPE_DEVICE);
}

static __inline__ __device__ unsigned int
atomicOr(unsigned int *address, unsigned int val)
{
	return __scoped_atomic_fetch_or(address, val, __ATOMIC_RELAXED, __MEMORY_SCOPE_DEVICE);
}

static __inline__ __device__ unsigned long long
atomicOr(unsigned long long *address, unsigned long long val)
{
	return __scoped_atomic_fetch_or(address, val, __ATOMIC_RELAXED, __MEMORY_SCOPE_DEVICE);
}

#endif /* __cplusplus && __CUDACC__ */

#endif /* CUDA_NATIVE_DEVICE_ATOMIC_FUNCTIONS_HPP_ */
