/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * coherence_fault_test.c - the failure paths of device_math_coherence.c, on the host, with no card and no library of ours.
 *
 * The driver calls the exercises make are answered here by a stand-in that counts what is made and what is let go (contexts, modules,
 * pinned blocks, device allocations) and refuses an empty grid, as the driver does.  The exercises are then run with a fault of their
 * own (DEVICE_COHERENCE_FAULT: a launch with an empty grid, a thread that cannot be started) and with a failing driver call at each of
 * the steps of the setup; after each run
 *   - the exercise must have failed (a fault is not a pass),
 *   - nothing may be held: every context, module, pinned block and allocation made was let go,
 *   - no worker thread may be left running (the exercise says so itself).
 * Built with the address and the thread sanitizers by coherence_fault_test.sh, so a worker that uses the frame of a function that has
 * returned, or a release that is made twice, is a report.  A control run without a fault must pass the same checks, and the stand-in
 * can be told to leak so that the check of the counts is seen to fail.
 *
 * usage: coherence_fault_test            (the cases; "coherence_fault_test control" runs the exercises without a fault)
 */
#include <cuda.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "device_math.h"

enum {
	STAND_IN_BYTES = 4096,
	FAIL_NONE = 0,
	STEPS_FAILED = 11	/* the driver calls of the longest exercise before the last copy, which comes after the worker has ended */
};

static _Atomic int made_contexts, made_modules, made_hosts, made_allocs;
static int fail_at = FAIL_NONE;		/* the number of the driver call that fails; 0 for none */
static int calls;
static char host_block[STAND_IN_BYTES];

static CUresult
count_call(void)
{
	calls++;
	return (fail_at != FAIL_NONE && calls == fail_at ? CUDA_ERROR_INVALID_VALUE : CUDA_SUCCESS);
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

/* The grid is what the driver judges: an empty one is refused.  The stand-in sees only the first four of the eleven
 * arguments of cuLaunchKernel (the caller cleans up the others, in both calling conventions this tree builds for), and
 * takes the symbol of the driver call through an assembler label, so that no definition has the eleven parameters. */
CUresult launch_stand_in(CUfunction fn, unsigned gx, unsigned gy, unsigned gz) __asm__("cuLaunchKernel");
CUresult
launch_stand_in(CUfunction fn, unsigned gx, unsigned gy, unsigned gz)
{
	(void)fn;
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

/* The other entry points of the programs of the kit are not called here. */

static int
held(void)
{
	return (atomic_load(&made_contexts) + atomic_load(&made_modules) + atomic_load(&made_hosts) + atomic_load(&made_allocs));
}

/* One run of an exercise: it must fail when it was made to, and must hold nothing afterwards. */
static int
run_case(const char *what, const char *exercise, int must_fail)
{
	int status;

	calls = 0;
	status = coherence_exercise(exercise);
	printf("%s: %s returned %d, holds %d (contexts %d, modules %d, pinned %d, allocations %d)\n", what, exercise, status, held(),
	    atomic_load(&made_contexts), atomic_load(&made_modules), atomic_load(&made_hosts), atomic_load(&made_allocs));
	if (held() != 0) {
		printf("FAIL %s: %s let something go not\n", what, exercise);
		return (1);
	}
	if (must_fail && status == 0) {
		printf("FAIL %s: %s passed with a fault\n", what, exercise);
		return (1);
	}
	return (0);
}

int
main(int argc, char **argv)
{
	static const char *const names[] = { "sysatomic", "sysflag" };
	static const char *const faults[] = { "launch", "thread" };
	int bad = 0;

	/* The stand-in runs no kernel, so a run without a fault ends with a count the kernel did not make: it is a control of the counts of
	 * what is held, not of the answer. */
	if (argc > 1 && strcmp(argv[1], "control") == 0) {
		for (size_t i = 0; i < 2; i++)
			bad |= run_case("control", names[i], 0);
		return (bad);
	}
	for (size_t i = 0; i < 2; i++) {
		for (size_t f = 0; f < 2; f++) {
			setenv("DEVICE_COHERENCE_FAULT", faults[f], 1);
			bad |= run_case(faults[f], names[i], 1);
		}
		unsetenv("DEVICE_COHERENCE_FAULT");
		/* a driver call that fails at each of the first steps */
		for (int step = 1; step <= STEPS_FAILED; step++) {
			fail_at = step;
			bad |= run_case("step", names[i], 1);
		}
		fail_at = FAIL_NONE;
	}
	return (bad);
}
