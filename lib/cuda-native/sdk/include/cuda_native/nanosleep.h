/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/nanosleep.h> - cuda-native SDK (Track #2433).  __nanosleep,
 * included by <cuda_runtime.h>, written from the CUDA Programming Guide and
 * the PTX ISA reference:
 *
 *   __nanosleep(ns)   suspend the calling thread for a duration close to ns
 *                     nanoseconds; the system may sleep longer or shorter
 *                     within an implementation-defined range (nanosleep.u32)
 *
 * The instruction exists from sm_70 (PTX ISA 6.3).  A device compile for an
 * older architecture is refused with a message that says so: a call that
 * returns at once would be a spin loop that sleeps for nothing.  It is a
 * device function: a host function that calls it does not compile.
 */
#ifndef CUDA_NATIVE_NANOSLEEP_H_
#define CUDA_NATIVE_NANOSLEEP_H_

#if defined(__cplusplus)

#include "host_defines.h"
#include "cuda_native/arch.h"

/* The first architecture with nanosleep. */
#define CUDA_NATIVE_NANOSLEEP_FIRST_ARCH 700

#if defined(__CUDA_ARCH__) && (__CUDA_ARCH__) < CUDA_NATIVE_NANOSLEEP_FIRST_ARCH
static __device__ void __nanosleep(unsigned int ns)
    __attribute__((unavailable("__nanosleep needs sm_70 or later: the PTX nanosleep instruction starts there")));
#else
static __device__ __forceinline__ void __nanosleep(unsigned int ns)
{
#if CUDA_NATIVE_DEVICE_ARCH_AT_LEAST(CUDA_NATIVE_NANOSLEEP_FIRST_ARCH)
	asm volatile("nanosleep.u32 %0;" :: "r"(ns));
#else
	(void)ns;
#endif
}
#endif

#undef CUDA_NATIVE_NANOSLEEP_FIRST_ARCH

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_NANOSLEEP_H_ */
