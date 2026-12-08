/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_concurrency.c - the launches of several threads on the fake
 * backend: one module and one function shared by every thread of a run,
 * and contexts made, used and destroyed in several threads at once.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>
#include "cuda_internal.h"

#include "t_shared.h"
#include "robust_test_internal.h"

static atomic_uint fake_runs, fake_inflight, fake_overlap;
static unsigned fake_seen[NTHREADS];	/* launches per thread id (grid x) */

static CUresult
fake_executor(const cuda_launch_request *r, void *user)
{
	unsigned id = r->grid[0] - 1, now;

	(void)user;
	now = atomic_fetch_add(&fake_inflight, 1) + 1;
	if (now > 1)
		atomic_fetch_add(&fake_overlap, 1);
	if (id < NTHREADS)
		__atomic_fetch_add(&fake_seen[id], 1, __ATOMIC_RELAXED);
	atomic_fetch_add(&fake_runs, 1);
	usleep(50);	/* long enough for the other threads to arrive */
	atomic_fetch_sub(&fake_inflight, 1);
	return (CUDA_SUCCESS);
}

/* One module and its function, shared by every thread of a launch run. */
static CUfunction shared_function;

struct worker {
	unsigned id;
	unsigned ok;		/* launches that answered CUDA_SUCCESS */
	unsigned bad;
	pthread_t thread;
	CUcontext ctx;		/* the context of the thread; null: shared */
};

static void *
fake_launcher(void *arg)
{
	struct worker *w = arg;
	CUdeviceptr buf = 0;
	void *kernel_args[2];
	uint32_t n = 64;
	unsigned i;

	if (w->ctx != NULL && cuCtxSetCurrent(w->ctx) != CUDA_SUCCESS) {
		w->bad++;
		return (NULL);
	}
	if (cuMemAlloc(&buf, 4096) != CUDA_SUCCESS) {
		w->bad++;
		return (NULL);
	}
	kernel_args[0] = &buf;
	kernel_args[1] = &n;
	for (i = 0; i < LAUNCHES; i++) {
		if (cuLaunchKernel(shared_function, w->id + 1, 1, 1, 32, 1, 1,
		    0, NULL, kernel_args, NULL) == CUDA_SUCCESS)
			w->ok++;
		else
			w->bad++;
	}
	if (cuMemFree(buf) != CUDA_SUCCESS)
		w->bad++;
	return (NULL);
}

/* Launches from NTHREADS threads on one context and one function: every
 * launch reaches the executor once and with its own grid. */
void
fake_threads(void)
{
	struct worker w[NTHREADS];
	CUcontext ctx = make_context();
	CUmodule m = NULL;
	unsigned i, total = 0;

	ROBUST_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&shared_function, m, "k"), CUDA_SUCCESS);
	atomic_store(&fake_runs, 0);
	atomic_store(&fake_overlap, 0);
	memset(fake_seen, 0, sizeof(fake_seen));
	cuda_fake_set_executor(fake_executor, NULL);
	memset(w, 0, sizeof(w));
	/* The threads have no current context of their own: the context is
	 * made current in each one (a context is bound to a thread). */
	for (i = 0; i < NTHREADS; i++) {
		w[i].id = i;
		w[i].ctx = ctx;
		CHECK_EQ(pthread_create(&w[i].thread, NULL, fake_launcher,
		    &w[i]), 0);
	}
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(pthread_join(w[i].thread, NULL), 0);
		CHECK_EQ(w[i].ok, LAUNCHES);
		CHECK_EQ(w[i].bad, 0);
		CHECK_EQ(fake_seen[i], LAUNCHES);
		total += w[i].ok;
	}
	CHECK_EQ(atomic_load(&fake_runs), total);
	CHECK_EQ(total, NTHREADS * LAUNCHES);
	/* the launches ran without the module lock: more than one was in
	 * the executor at once at some time is allowed, none is lost */
	printf("fake threads: %u launches, %u overlapped\n", total,
	    atomic_load(&fake_overlap));
	cuda_fake_set_executor(NULL, NULL);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* Contexts made, used and destroyed in several threads at once. */
static void *
fake_context_cycle(void *arg)
{
	struct worker *w = arg;
	unsigned i;

	for (i = 0; i < 20; i++) {
		CUcontext ctx = NULL;
		CUdeviceptr p = 0;
		CUmodule m = NULL;
		CUfunction f = NULL;
		void *args[2];
		uint32_t count = 8;
		char host[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
		char back[8] = { 0 };

		if (cuCtxCreate(&ctx, 0, 0) != CUDA_SUCCESS ||
		    cuCtxSetCurrent(ctx) != CUDA_SUCCESS ||
		    cuMemAlloc(&p, 4096) != CUDA_SUCCESS ||
		    cuMemcpyHtoD(p, host, sizeof(host)) != CUDA_SUCCESS ||
		    cuMemcpyDtoH(back, p, sizeof(back)) != CUDA_SUCCESS ||
		    memcmp(host, back, sizeof(host)) != 0 ||
		    cuModuleLoadData(&m, kernel_ptx) != CUDA_SUCCESS ||
		    cuModuleGetFunction(&f, m, "k") != CUDA_SUCCESS) {
			w->bad++;
			continue;
		}
		args[0] = &p;
		args[1] = &count;
		if (cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL)
		    != CUDA_SUCCESS)
			w->bad++;
		/* a pointer of this context is nobody else's: the pattern
		 * above came back unchanged although the other threads wrote
		 * theirs into their own memory */
		if (cuMemFree(p) != CUDA_SUCCESS ||
		    cuModuleUnload(m) != CUDA_SUCCESS ||
		    cuCtxDestroy(ctx) != CUDA_SUCCESS)
			w->bad++;
		else
			w->ok++;
	}
	return (NULL);
}

void
fake_threads_contexts(void)
{
	struct worker w[NTHREADS];
	unsigned i;

	memset(w, 0, sizeof(w));
	for (i = 0; i < NTHREADS; i++)
		CHECK_EQ(pthread_create(&w[i].thread, NULL,
		    fake_context_cycle, &w[i]), 0);
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(pthread_join(w[i].thread, NULL), 0);
		CHECK_EQ(w[i].bad, 0);
		CHECK_EQ(w[i].ok, 20);
	}
}
