/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <host_defines.h> - cuda-native SDK.  The CUDA C++ execution
 * space and memory space keywords, spelled as the clang attributes that
 * implement them.  clang's CUDA runtime wrapper includes this file by name.
 */
#ifndef CUDA_NATIVE_HOST_DEFINES_H_
#define CUDA_NATIVE_HOST_DEFINES_H_

#if !defined(__clang__)
#error "cuda-native headers are for clang's CUDA mode (clang -x cuda)"
#endif

/* Host-only C++ can include these headers without CUDA execution spaces. */
#if defined(__CUDA__)
#define __host__ __attribute__((host))
#define __device__ __attribute__((device))
#define __global__ __attribute__((global))
#else
#define __host__
#define __device__
#define __global__
#endif

/* Memory spaces. */
#define __shared__ __attribute__((shared))
#define __constant__ __attribute__((constant))
#define __managed__ __attribute__((managed))

/*
 * Inlining and launch bounds.  __noinline__ is not defined here: clang
 * knows it as a keyword in CUDA mode, and a macro would break the
 * __attribute__((__noinline__)) spelling that system headers use.
 */
#define __forceinline__ __inline__ __attribute__((always_inline))
#define __launch_bounds__(...) __attribute__((launch_bounds(__VA_ARGS__)))

/* Alignment and builtin-type markers. */
#define __align__(n) __attribute__((aligned(n)))
#define __builtin_align__(n) __align__(n)
#define __device_builtin__
#define __cudart_builtin__
#define __location__(a) __attribute__((a))

/* The default argument of a Runtime API function, in C++ only: the reference
 * documents cudaStreamWaitEvent(stream, event, flags = 0) and others. */
#if defined(__cplusplus)
#define __dv(value) = value
#else
#define __dv(value)
#endif

/* Restricted pointers in kernels. */
#define __restrict__ __restrict

#endif /* CUDA_NATIVE_HOST_DEFINES_H_ */
