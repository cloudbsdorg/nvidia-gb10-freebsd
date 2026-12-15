/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/pdl.h> - cuda-native SDK (Track #2433).  The device calls of
 * programmatic dependent launch, included by <cuda_runtime.h>, written from
 * the CUDA Programming Guide and the PTX ISA reference:
 *
 *   cudaGridDependencySynchronize()
 *       wait until the grids this grid depends on have completed and their
 *       memory is visible (griddepcontrol.wait)
 *   cudaTriggerProgrammaticLaunchCompletion()
 *       tell the grids that depend on this one that they may start, once
 *       every block has called it or exited (griddepcontrol.launch_dependents)
 *
 * The instructions exist from sm_90 (PTX ISA 7.8).  Below that the calls do
 * nothing, and in a grid that was launched without the programmatic
 * serialization attribute (cudaLaunchAttributeProgrammaticStreamSerialization)
 * they return at once: a dependent grid then starts after the primary one
 * has completed, which is correct, only not overlapped.  They are device
 * functions: a host function that calls one does not compile.
 */
#ifndef CUDA_NATIVE_PDL_H_
#define CUDA_NATIVE_PDL_H_

#if defined(__cplusplus)

#include "host_defines.h"
#include "cuda_native/arch.h"

/* The first architecture with griddepcontrol. */
#define CUDA_NATIVE_PDL_FIRST_ARCH 900

static __device__ __forceinline__ void cudaGridDependencySynchronize(void)
{
#if CUDA_NATIVE_DEVICE_ARCH_AT_LEAST(CUDA_NATIVE_PDL_FIRST_ARCH)
	asm volatile("griddepcontrol.wait;" ::: "memory");
#endif
}

static __device__ __forceinline__ void cudaTriggerProgrammaticLaunchCompletion(void)
{
#if CUDA_NATIVE_DEVICE_ARCH_AT_LEAST(CUDA_NATIVE_PDL_FIRST_ARCH)
	asm volatile("griddepcontrol.launch_dependents;" ::: "memory");
#endif
}

#undef CUDA_NATIVE_PDL_FIRST_ARCH

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_PDL_H_ */
