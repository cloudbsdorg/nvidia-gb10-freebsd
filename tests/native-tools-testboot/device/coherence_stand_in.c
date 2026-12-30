/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * coherence_stand_in.c - a stand-in for the driver calls of the coherence exercises (device_math_coherence.c), for their host tests:
 * it counts the contexts, modules, pinned blocks and allocations made and let go, refuses an empty grid as the driver does, and fails
 * the driver call whose number is stand_in_fail_at.  It runs no kernel.
 */
#include <cuda.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "coherence_stand_in.h"

_Atomic int made_contexts, made_modules, made_hosts, made_allocs;
int stand_in_fail_at = FAIL_NONE;	/* the number of the driver call that fails; 0 for none */
int stand_in_calls;
static char host_block[STAND_IN_BYTES];

static CUresult
count_call(void)
{
	stand_in_calls++;
	return (stand_in_fail_at != FAIL_NONE && stand_in_calls == stand_in_fail_at ? CUDA_ERROR_INVALID_VALUE : CUDA_SUCCESS);
}

CUresult cuInit(unsigned int flags) { (void)flags; return (count_call()); }
CUresult cuDeviceGet(CUdevice *device, int ordinal) { *device = ordinal; return (count_call()); }

CUresult
cuCtxCreate(CUcontext *ctx, unsigned int flags, CUdevice dev)
{
	CUresult r = count_call();

	(void)flags;
	(void)dev;
	if (r == CUDA_SUCCESS) {
		atomic_fetch_add(&made_contexts, 1);
		*ctx = (CUcontext)(uintptr_t)1;
	}
	return (r);
}

CUresult
cuCtxDestroy(CUcontext ctx)
{
	(void)ctx;
	atomic_fetch_sub(&made_contexts, 1);
	return (CUDA_SUCCESS);
}

CUresult
cuModuleLoadData(CUmodule *module, const void *image)
{
	CUresult r = count_call();

	(void)image;
	if (r == CUDA_SUCCESS) {
		atomic_fetch_add(&made_modules, 1);
		*module = (CUmodule)(uintptr_t)1;
	}
	return (r);
}

CUresult
cuModuleUnload(CUmodule module)
{
	(void)module;
	atomic_fetch_sub(&made_modules, 1);
	return (CUDA_SUCCESS);
}

CUresult
cuModuleGetFunction(CUfunction *fn, CUmodule module, const char *name)
{
	(void)module;
	(void)name;
	*fn = (CUfunction)(uintptr_t)1;
	return (count_call());
}

CUresult
cuMemHostAlloc(void **host, size_t bytes, unsigned int flags)
{
	CUresult r = count_call();

	(void)flags;
	if (r == CUDA_SUCCESS && bytes <= sizeof(host_block)) {
		atomic_fetch_add(&made_hosts, 1);
		*host = host_block;
	}
	return (r);
}

CUresult
cuMemFreeHost(void *host)
{
	(void)host;
	atomic_fetch_sub(&made_hosts, 1);
	return (CUDA_SUCCESS);
}

CUresult
cuMemHostGetDevicePointer(CUdeviceptr *dev, void *host, unsigned int flags)
{
	(void)flags;
	*dev = (CUdeviceptr)(uintptr_t)host;
	return (count_call());
}

CUresult
cuMemAlloc(CUdeviceptr *ptr, size_t bytes)
{
	CUresult r = count_call();

	(void)bytes;
	if (r == CUDA_SUCCESS) {
		atomic_fetch_add(&made_allocs, 1);
		*ptr = (CUdeviceptr)(uintptr_t)host_block;
	}
	return (r);
}

CUresult
cuMemFree(CUdeviceptr ptr)
{
	(void)ptr;
	atomic_fetch_sub(&made_allocs, 1);
	return (CUDA_SUCCESS);
}

CUresult cuMemcpyHtoD(CUdeviceptr dst, const void *src, size_t n) { (void)dst; (void)src; (void)n; return (count_call()); }
CUresult cuMemcpyDtoH(void *dst, CUdeviceptr src, size_t n) { (void)dst; (void)src; (void)n; return (count_call()); }
CUresult cuCtxSynchronize(void) { return (count_call()); }

/* The grid is what the driver judges: an empty one is refused. */
/* #lizard forgives -- the eleven parameters are the signature of cuLaunchKernel in the CUDA driver API (cuda.h): this stand-in is linked in place of it */
CUresult
cuLaunchKernel(CUfunction fn, unsigned gx, unsigned gy, unsigned gz, unsigned bx, unsigned by, unsigned bz, unsigned shared,
    CUstream stream, void **params, void **extra)
{
	(void)fn; (void)bx; (void)by; (void)bz; (void)shared; (void)stream; (void)params; (void)extra;
	if (gx == 0 || gy == 0 || gz == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	return (count_call());
}

CUresult
cuGetErrorName(CUresult error, const char **name)
{
	*name = error == CUDA_SUCCESS ? "CUDA_SUCCESS" : "CUDA_ERROR";
	return (CUDA_SUCCESS);
}

