/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * coherence_stand_in.c - a stand-in for the driver calls of the coherence exercises (device_math_coherence.c), for their host tests.
 * It counts the contexts, modules, pinned blocks and allocations made and let go (and the releases of what was never made), refuses an
 * empty grid as the driver does, and fails the driver call whose number is stand_in_fail_at, naming it.
 *
 * It plays the two kernels of the exercises: the launch runs on the launching thread what the kernel does to the memory the exercise
 * gave it, with the same protocol (the words of coherence_layout.h): count adds from every thread, meets the CPU at the midpoint and
 * stays until the CPU is done; exchange answers the flag of each round.  So a run without a fault passes the checks of the exercise,
 * and a failure of the exercise is the fault's and not a result that never arrived.
 */
#include <cuda.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "coherence_layout.h"
#include "coherence_stand_in.h"

_Atomic int made_contexts, made_modules, made_hosts, made_allocs, stand_in_bad_releases;
_Atomic int stand_in_played_count, stand_in_played_exchange;
int stand_in_fail_at = FAIL_NONE;	/* the number of the driver call that fails; 0 for none */
int stand_in_calls;
const char *stand_in_failed_call;
static char host_block[STAND_IN_BYTES];
static char device_block[STAND_IN_BYTES];

static CUresult
count_call(const char *name)
{
	stand_in_calls++;
	if (stand_in_fail_at != FAIL_NONE && stand_in_calls == stand_in_fail_at) {
		stand_in_failed_call = name;
		return (CUDA_ERROR_INVALID_VALUE);
	}
	return (CUDA_SUCCESS);
}

/* a release of what is held: down by one, and a release of what was not made is a bad one */
static void
release(_Atomic int *held)
{
	if (atomic_fetch_sub(held, 1) <= 0) {
		atomic_fetch_add(held, 1);
		atomic_fetch_add(&stand_in_bad_releases, 1);
	}
}

/* The capability of the card is the one DEVICE_PTX_SM names in the host tests; the driver is not asked, so that no counted call is spent on it. */
CUresult
cuDeviceGetAttribute(int *value, CUdevice_attribute attribute, CUdevice dev)
{
	(void)attribute; (void)dev;
	*value = 0;
	return (CUDA_ERROR_NOT_SUPPORTED);
}

CUresult cuInit(unsigned int flags) { (void)flags; return (count_call("cuInit")); }
CUresult cuDeviceGet(CUdevice *device, int ordinal) { *device = ordinal; return (count_call("cuDeviceGet")); }

CUresult
cuCtxCreate(CUcontext *ctx, unsigned int flags, CUdevice dev)
{
	CUresult r = count_call("cuCtxCreate");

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
	release(&made_contexts);
	return (CUDA_SUCCESS);
}

CUresult
cuModuleLoadData(CUmodule *module, const void *image)
{
	CUresult r = count_call("cuModuleLoadData");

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
	release(&made_modules);
	return (CUDA_SUCCESS);
}

/* The functions of the module: the kernels this stand-in can play, found by name; a function is the address of its entry. */
struct kernel {
	const char *name;
};
static const struct kernel kernels[] = { { "count" }, { "exchange" } };

CUresult
cuModuleGetFunction(CUfunction *fn, CUmodule module, const char *name)
{
	CUresult r = count_call("cuModuleGetFunction");

	(void)module;
	*fn = NULL;
	for (size_t i = 0; r == CUDA_SUCCESS && i < sizeof(kernels) / sizeof(kernels[0]); i++)
		if (strcmp(kernels[i].name, name) == 0)
			*fn = (CUfunction)(uintptr_t)&kernels[i];
	return (r == CUDA_SUCCESS && *fn == NULL ? CUDA_ERROR_NOT_FOUND : r);
}

CUresult
cuMemHostAlloc(void **host, size_t bytes, unsigned int flags)
{
	CUresult r = count_call("cuMemHostAlloc");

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
	release(&made_hosts);
	return (CUDA_SUCCESS);
}

CUresult
cuMemHostGetDevicePointer(CUdeviceptr *dev, void *host, unsigned int flags)
{
	(void)flags;
	*dev = (CUdeviceptr)(uintptr_t)host;
	return (count_call("cuMemHostGetDevicePointer"));
}

CUresult
cuMemAlloc(CUdeviceptr *ptr, size_t bytes)
{
	CUresult r = count_call("cuMemAlloc");

	if (r == CUDA_SUCCESS && bytes <= sizeof(device_block)) {
		atomic_fetch_add(&made_allocs, 1);
		*ptr = (CUdeviceptr)(uintptr_t)device_block;
	}
	return (r);
}

CUresult
cuMemFree(CUdeviceptr ptr)
{
	(void)ptr;
	release(&made_allocs);
	return (CUDA_SUCCESS);
}

/* The device memory is a block of this process: a copy is a copy. */
CUresult
cuMemcpyHtoD(CUdeviceptr dst, const void *src, size_t n)
{
	CUresult r = count_call("cuMemcpyHtoD");

	if (r == CUDA_SUCCESS)
		memcpy((void *)(uintptr_t)dst, src, n);
	return (r);
}

CUresult
cuMemcpyDtoH(void *dst, CUdeviceptr src, size_t n)
{
	CUresult r = count_call("cuMemcpyDtoH");

	if (r == CUDA_SUCCESS)
		memcpy(dst, (const void *)(uintptr_t)src, n);
	return (r);
}

CUresult cuCtxSynchronize(void) { return (count_call("cuCtxSynchronize")); }

/* A word of the memory the kernel was given: its address is the one the exercise computed, a byte offset from a base. */
static _Atomic uint32_t *
word_at(CUdeviceptr base, unsigned offset)
{
	return ((_Atomic uint32_t *)(uintptr_t)(base + offset));
}

/* Poll an acquire load of the word until it is want, at most limit times: 1 it came, 0 it did not. */
static int
poll_for(_Atomic uint32_t *word, uint32_t want, uint32_t limit)
{
	for (uint32_t spins = 0; spins < limit; spins++)
		if (atomic_load_explicit(word, memory_order_acquire) == want)
			return (1);
	return (0);
}

/* What count does, for all its threads (the threads of one block run one after another here, which is a schedule the kernel allows). */
static void
play_count(unsigned threads, void **params)
{
	CUdeviceptr ctr = *(CUdeviceptr *)params[0], ctl = *(CUdeviceptr *)params[2];
	uint32_t n = *(uint32_t *)params[1], limit = *(uint32_t *)params[3], mid = *(uint32_t *)params[4], half = n >> 1;

	atomic_fetch_add(word_at(ctl, COHERENCE_OFF_ARRIVED), threads);
	atomic_fetch_add(word_at(ctr, 0), threads * half);
	atomic_fetch_add_explicit(word_at(ctl, COHERENCE_OFF_GPU_HALF), threads, memory_order_release);
	if (poll_for(word_at(ctl, COHERENCE_OFF_CPU_HALF), 1, limit)) {
		if (atomic_load_explicit(word_at(ctr, 0), memory_order_acquire) != mid)
			atomic_fetch_add(word_at(ctl, COHERENCE_OFF_GPU_BAD), threads);
		atomic_fetch_add_explicit(word_at(ctl, COHERENCE_OFF_GPU_SAMPLED), threads, memory_order_release);
		if (!poll_for(word_at(ctl, COHERENCE_OFF_CPU_SAMPLED), 1, limit))
			atomic_fetch_add(word_at(ctl, COHERENCE_OFF_LATE), threads);
	} else {
		atomic_fetch_add(word_at(ctl, COHERENCE_OFF_LATE), threads);
	}
	atomic_fetch_add(word_at(ctr, 0), threads * (n - half));
	if (!poll_for(word_at(ctl, COHERENCE_OFF_CPU_DONE), 1, limit))
		atomic_fetch_add(word_at(ctl, COHERENCE_OFF_LATE), threads);
	atomic_fetch_add(&stand_in_played_count, 1);
}

/* What exchange does: one thread answers the flag of every round with the data it was given. */
static void
play_exchange(void **params)
{
	CUdeviceptr area = *(CUdeviceptr *)params[0], res = *(CUdeviceptr *)params[2];
	uint32_t rounds = *(uint32_t *)params[1], limit = *(uint32_t *)params[3], stale = 0, late = 0;

	for (uint32_t i = 1; i <= rounds; i++) {
		if (!poll_for(word_at(area, COHERENCE_OFF_FLAG_TO_GPU), i, limit)) {
			late++;
			break;
		}
		if (atomic_load_explicit(word_at(area, COHERENCE_OFF_DATA_TO_GPU), memory_order_relaxed) != i)
			stale++;
		atomic_store_explicit(word_at(area, COHERENCE_OFF_DATA_TO_CPU), i, memory_order_relaxed);
		atomic_store_explicit(word_at(area, COHERENCE_OFF_FLAG_TO_CPU), i, memory_order_release);
	}
	atomic_store_explicit(word_at(res, COHERENCE_RESULT_STALE_BYTES), stale, memory_order_relaxed);
	atomic_store_explicit(word_at(res, COHERENCE_RESULT_LATE_BYTES), late, memory_order_relaxed);
	atomic_fetch_add(&stand_in_played_exchange, 1);
}

/* The grid is what the driver judges: an empty one is refused.  A launch that is not refused plays the kernel. */
/* #lizard forgives -- the eleven parameters are the signature of cuLaunchKernel in the CUDA driver API (cuda.h): this stand-in is linked in place of it */
CUresult
cuLaunchKernel(CUfunction fn, unsigned gx, unsigned gy, unsigned gz, unsigned bx, unsigned by, unsigned bz, unsigned shared,
    CUstream stream, void **params, void **extra)
{
	const struct kernel *kernel = (const struct kernel *)(uintptr_t)fn;
	CUresult r;

	(void)shared; (void)stream; (void)extra;
	if (gx == 0 || gy == 0 || gz == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	r = count_call("cuLaunchKernel");
	if (r != CUDA_SUCCESS)
		return (r);
	if (strcmp(kernel->name, "count") == 0)
		play_count(gx * gy * gz * bx * by * bz, params);
	else
		play_exchange(params);
	return (CUDA_SUCCESS);
}

CUresult
cuGetErrorName(CUresult error, const char **name)
{
	*name = error == CUDA_SUCCESS ? "CUDA_SUCCESS" : STAND_IN_ERROR;
	return (CUDA_SUCCESS);
}

/* The reason the library names for the last failure of this thread: the stand-in names none.  The device programs print the library's own
 * reason beside the name of an error (the CHECK macros call cudaNativeFailureReason), so a host test that links them needs the symbol. */
const char *
cudaNativeFailureReason(void)
{
	return ("");
}
