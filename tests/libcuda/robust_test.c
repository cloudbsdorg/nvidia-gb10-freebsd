/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test.c - the misuse, concurrency and leak tests of libcuda
 * (testing-standard rules 17 to 20): bad and stale handles, double frees,
 * use after the context is destroyed, concurrent launches from several
 * threads, and the resources left behind after N and after 10N repetitions.
 *
 * The library sources are compiled into this program (CUDA_NATIVE_TESTING),
 * so the fake launch executor and the nvrm launch ops are reachable.  Two
 * halves:
 *   fake  the public API on the fake backend (CUDA_NATIVE_BACKEND=fake)
 *   nvrm  the launch ops of the nvrm provider against a scripted compute
 *         interface of libnvrm whose calls are safe to make from threads
 *
 * Usage: robust_test fake | nvrm | all | review-image | review-zero |
 *        review-free | review-copy | review-held | review-primary |
 *        review-retain
 * The checks are made on the main thread: a worker records what it saw in
 * its own slot and the main thread checks the slots after the join, so the
 * counters of t.h are not shared.
 */
#include <sys/types.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#include <sys/mman.h>

#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <malloc_np.h>
#include <pthread.h>
#include <pthread_np.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_nvrm_compute.h"
#include "t.h"
#include "nv_image.h"

/* A sanitizer replaces the allocator: its own checks stand for the heap. */
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define SANITIZED	1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define SANITIZED	1
#endif
#endif
#ifndef SANITIZED
#define SANITIZED	0
#endif

#define NTHREADS	4
#define LAUNCHES	200		/* per thread */
#define LEAK_N		50		/* N; the long run is 10N */
#define WARMUP		10
#define SLACK_BYTES	8192		/* what does not scale with N */

static const char kernel_ptx[] =
    ".version 8.0\n"
    ".target sm_120\n"
    ".address_size 64\n"
    ".visible .entry k(\n"
    "\t.param .u64 k_param_0,\n"
    "\t.param .u32 k_param_1\n"
    ")\n{\n\tret;\n}\n";

/* What the compiler of the nvrm half answers: the code of entry k. */
static const char nv_answer[] = "NVPTXIMG 1\nentry k 2 4 0 0\nXY\nend\n";

/* ---- what the process holds ------------------------------------------- */

static unsigned
open_fds(void)
{
	unsigned n = 0;
	int fd, max = getdtablesize();

	for (fd = 0; fd < max && fd < 4096; fd++)
		if (fcntl(fd, F_GETFD) != -1)
			n++;
	return (n);
}

/* Bytes the allocator holds for the program, all threads; 0 when the
 * allocator does not say (a sanitizer replaces it: its own checks apply). */
static size_t
heap_bytes(void)
{
	uint64_t epoch = 1, allocated = 0;
	size_t len = sizeof(epoch);

	mallctl("thread.tcache.flush", NULL, NULL, NULL, 0);
	if (SANITIZED || mallctl("epoch", &epoch, &len, &epoch, len) != 0)
		return (0);
	len = sizeof(allocated);
	if (mallctl("stats.allocated", &allocated, &len, NULL, 0) != 0)
		return (0);
	return ((size_t)allocated);
}

/* The growth of N and of 10N repetitions of one cycle: what is left behind
 * must not scale with the repetitions. */
static void
leak_check(const char *what, void (*cycle)(void),
    unsigned (*held)(void))
{
	size_t h0, h1, h2;
	unsigned f0, f1, f2, o0, o1, o2, i;

	for (i = 0; i < WARMUP; i++)
		cycle();
	h0 = heap_bytes();
	f0 = open_fds();
	o0 = held != NULL ? held() : 0;
	for (i = 0; i < LEAK_N; i++)
		cycle();
	h1 = heap_bytes();
	f1 = open_fds();
	o1 = held != NULL ? held() : 0;
	for (i = 0; i < 9 * LEAK_N; i++)
		cycle();
	h2 = heap_bytes();
	f2 = open_fds();
	o2 = held != NULL ? held() : 0;
	printf("leak %s: heap +%zd after N, +%zd after 10N; fds %u %u %u; "
	    "objects %u %u %u\n", what, (ssize_t)(h1 - h0), (ssize_t)(h2 - h0),
	    f0, f1, f2, o0, o1, o2);
	/* the 10N run holds no more than the N run (plus what does not
	 * scale), and a bounded heap does not grow past N */
	CHECK(h2 <= h1 + SLACK_BYTES);
	CHECK_EQ(f1, f0);
	CHECK_EQ(f2, f0);
	CHECK_EQ(o1, o0);
	CHECK_EQ(o2, o0);
}

/* ---- the fake backend: the public API ---------------------------------- */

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

static CUcontext
make_context(void)
{
	CUcontext ctx = NULL;

	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	return (ctx);
}

/* Handles that were never given out, and handles that point somewhere the
 * library never allocated: every call refuses and none crashes. */
static void
fake_bad_handles(void)
{
	static const uintptr_t junk[] = { 0x10, 0xdeadbeef, ~(uintptr_t)0 };
	CUcontext ctx = make_context();
	CUdeviceptr p = 0;
	CUmodule m = NULL;
	CUfunction f = NULL;
	CUdeviceptr gp;
	size_t gs;
	char host[16] = { 0 };
	unsigned i;

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	for (i = 0; i < sizeof(junk) / sizeof(junk[0]); i++) {
		CUmodule bm = (CUmodule)junk[i];
		CUfunction bf = (CUfunction)junk[i];
		CUcontext bc = (CUcontext)junk[i];
		CUdeviceptr bp = (CUdeviceptr)junk[i];

		CHECK(cuMemFree(bp) != CUDA_SUCCESS);
		CHECK(cuMemFreeHost((void *)junk[i]) != CUDA_SUCCESS);
		CHECK(cuMemcpyHtoD(bp, host, sizeof(host)) != CUDA_SUCCESS);
		CHECK(cuMemcpyDtoH(host, bp, sizeof(host)) != CUDA_SUCCESS);
		CHECK(cuMemcpyDtoD(p, bp, sizeof(host)) != CUDA_SUCCESS);
		CHECK(cuMemcpyDtoD(bp, p, sizeof(host)) != CUDA_SUCCESS);
		CHECK(cuMemsetD8(bp, 1, 8) != CUDA_SUCCESS);
		CHECK(cuModuleUnload(bm) != CUDA_SUCCESS);
		CHECK(cuModuleGetFunction(&f, bm, "k") != CUDA_SUCCESS);
		CHECK(cuModuleGetGlobal(&gp, &gs, bm, "g") != CUDA_SUCCESS);
		CHECK(cuLaunchKernel(bf, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL)
		    != CUDA_SUCCESS);
		CHECK(cuCtxSetCurrent(bc) != CUDA_SUCCESS);
		CHECK(cuCtxDestroy(bc) != CUDA_SUCCESS);
	}
	/* the failures left the real objects alone */
	CHECK_EQ(cuMemcpyHtoD(p, host, sizeof(host)), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	/* an address inside an allocation is not the allocation */
	CHECK(cuMemFree(p + 16) != CUDA_SUCCESS);
	/* a function is not a module, a module is not a context, a context is
	 * not a pointer */
	CHECK(cuModuleUnload((CUmodule)f) != CUDA_SUCCESS);
	CHECK(cuLaunchKernel((CUfunction)m, 1, 1, 1, 1, 1, 1, 0, NULL, NULL,
	    NULL) != CUDA_SUCCESS);
	CHECK(cuCtxDestroy((CUcontext)m) != CUDA_SUCCESS);
	CHECK(cuMemFree((CUdeviceptr)(uintptr_t)ctx) != CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* Freeing twice: the second call is refused and the first one's effect
 * stands.  A new object made after the free is not hit by a stale call. */
static void
fake_double_free(void)
{
	CUcontext ctx = make_context();
	CUdeviceptr p = 0, q = 0;
	void *h = NULL;
	CUmodule m = NULL, m2 = NULL;
	char host[8] = { 0 };

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK(cuMemFree(p) != CUDA_SUCCESS);
	/* the stale address names nothing now, even when a later allocation
	 * is given the same address: the later one stays alive after the
	 * stale free fails or frees only one object, never two */
	CHECK_EQ(cuMemAlloc(&q, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(q), CUDA_SUCCESS);
	CHECK(cuMemFree(q) != CUDA_SUCCESS);
	CHECK(cuMemcpyHtoD(q, host, sizeof(host)) != CUDA_SUCCESS);

	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(h), CUDA_SUCCESS);
	CHECK(cuMemFreeHost(h) != CUDA_SUCCESS);

	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK(cuModuleUnload(m) != CUDA_SUCCESS);
	/* a module made after the unload is not unloaded by the stale one */
	CHECK_EQ(cuModuleLoadData(&m2, kernel_ptx), CUDA_SUCCESS);
	if (m2 == m)
		printf("note: the second module has the address of the first\n");
	CHECK_EQ(cuModuleUnload(m2), CUDA_SUCCESS);
	CHECK(cuModuleUnload(m2) != CUDA_SUCCESS);

	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	CHECK(cuCtxDestroy(ctx) != CUDA_SUCCESS);
}

/* What a destroyed context owned is gone with it, and another context
 * cannot use it either. */
static void
fake_use_after_destroy(void)
{
	CUcontext a = make_context(), b;
	CUdeviceptr p = 0;
	void *h = NULL;
	CUmodule m = NULL;
	CUfunction f = NULL;
	char buf[16] = { 0 };

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(a), CUDA_SUCCESS);

	/* no current context now: every call says so */
	CHECK_EQ(cuMemFree(p), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemcpyHtoD(p, buf, sizeof(buf)), CUDA_ERROR_INVALID_CONTEXT);
	/* a context that never existed cannot be made current again */
	CHECK(cuCtxSetCurrent(a) != CUDA_SUCCESS);
	/* another context: the pointer, module and function of the first
	 * one are refused */
	b = make_context();
	CHECK(cuMemFree(p) != CUDA_SUCCESS);
	CHECK(cuMemcpyHtoD(p, buf, sizeof(buf)) != CUDA_SUCCESS);
	CHECK(cuMemcpyDtoH(buf, p, sizeof(buf)) != CUDA_SUCCESS);
	CHECK(cuMemFreeHost(h) != CUDA_SUCCESS);
	CHECK(cuModuleUnload(m) != CUDA_SUCCESS);
	CHECK(cuModuleGetFunction(&f, m, "k") != CUDA_SUCCESS);
	CHECK(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL)
	    != CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(b), CUDA_SUCCESS);
}

/* Two live contexts: what one of them owns is not usable through the
 * other. */
static void
fake_cross_context(void)
{
	CUcontext a = make_context(), b;
	CUdeviceptr p = 0;
	CUmodule m = NULL;
	CUfunction f = NULL;
	char buf[16] = { 0 };
	void *args[2];
	uint32_t count = 4;

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	args[0] = &p;
	args[1] = &count;
	b = make_context();	/* current now */
	CHECK(cuMemcpyHtoD(p, buf, sizeof(buf)) != CUDA_SUCCESS);
	CHECK(cuMemFree(p) != CUDA_SUCCESS);
	/* (a module is unloaded by its handle, whichever context is current:
	 * the module knows its own) */
	CHECK(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL)
	    != CUDA_SUCCESS);
	/* nothing was lost by the refusals */
	CHECK_EQ(cuCtxSetCurrent(a), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(p, buf, sizeof(buf)), CUDA_SUCCESS);
	CHECK_EQ(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(a), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(b), CUDA_SUCCESS);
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
static void
fake_threads(void)
{
	struct worker w[NTHREADS];
	CUcontext ctx = make_context();
	CUmodule m = NULL;
	unsigned i, total = 0;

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

static void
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

static void
fake_cycle(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0, q = 0;
	CUmodule m = NULL;
	CUfunction f = NULL;
	void *h = NULL, *args[2];
	uint32_t count = 8;
	char host[8] = { 0 };

	args[0] = &p;
	args[1] = &count;
	if (cuCtxCreate(&ctx, 0, 0) != CUDA_SUCCESS ||
	    cuCtxSetCurrent(ctx) != CUDA_SUCCESS) {
		CHECK(0);
		return;
	}
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(p, host, sizeof(host)), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&f, m, "k"), CUDA_SUCCESS);
	CHECK_EQ(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, args, NULL),
	    CUDA_SUCCESS);
	/* a launch that is refused (no arguments for a kernel that has
	 * some), a name the module lacks and a size of zero leave nothing
	 * behind either */
	CHECK(cuLaunchKernel(f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, NULL)
	    != CUDA_SUCCESS);
	CHECK(cuModuleGetFunction(&f, m, "nothing") != CUDA_SUCCESS);
	CHECK(cuMemAlloc(&q, 0) != CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(m), CUDA_SUCCESS);
#ifdef ROBUST_MUTANT_LEAK
	(void)malloc(256);	/* the mutant: every cycle leaves a block */
#endif
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* A cycle that is left half done: the context goes with its module and its
 * memory, which are never freed by the caller. */
static void
fake_cycle_abandoned(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0;
	CUmodule m = NULL;
	void *h = NULL;

	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	CHECK_EQ(cuModuleLoadData(&m, kernel_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* The counters of the leak check can move: a leak of 1 MiB shows. */
static void
leak_counters_work(void)
{
	size_t before = heap_bytes(), during;
	unsigned fds = open_fds();
	void *leak = malloc(1 << 20);
	int fd = open("/dev/null", O_RDONLY);

	memset(leak, 1, 1 << 20);
	during = heap_bytes();
	if (before != 0)
		CHECK(during >= before + (1 << 20));
	CHECK_EQ(open_fds(), fds + 1);
	close(fd);
	free(leak);
}

/* ---- review findings of #2429: image bounds, racing frees, primary ------- */

/* cuModuleLoadData takes no length: the text ends at its NUL.  An image that
 * is cut short, or one that begins like a cubin or a fat binary and stops,
 * is read no further than its NUL: each one ends on the last byte before an
 * inaccessible page, so a read of one byte more is a fault. */
static void
fake_image_bounds(void)
{
	static const struct {
		const unsigned char bytes[8];
		size_t len;	/* with the NUL */
	} images[] = {
		{ { 0 }, 1 },
		{ { 'a', 0 }, 2 },
		{ { 0x7f, 0 }, 2 },
		{ { 0x7f, 'E', 0 }, 3 },
		{ { 0x7f, 'E', 'L', 0 }, 4 },
		{ { 0x50, 0 }, 2 },
		{ { 0x50, 0xed, 0 }, 3 },
		{ { 0x50, 0xed, 0x55, 0 }, 4 },
	};
	size_t page = (size_t)getpagesize(), i;
	unsigned char *map;
	CUcontext ctx;

	ctx = make_context();
	map = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0);
	CHECK(map != MAP_FAILED);
	if (map == MAP_FAILED)
		return;
	CHECK_EQ(mprotect(map + page, page, PROT_NONE), 0);
	for (i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
		unsigned char *image = map + page - images[i].len;
		CUmodule m = NULL;
		CUresult r;

		memcpy(image, images[i].bytes, images[i].len);
		r = cuModuleLoadData(&m, image);
		/* the text is not a PTX module: it is refused, never loaded */
		CHECK(r != CUDA_SUCCESS);
		CHECK(m == NULL);
	}
	munmap(map, 2 * page);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

#define RACE_ROUNDS	1500
#define RACE_THREADS	4

struct race {
	pthread_barrier_t start, end;
	CUcontext ctx;
	CUdeviceptr ptr;
	unsigned rounds;
	unsigned ok[RACE_THREADS];	/* answers: success */
	unsigned invalid[RACE_THREADS];	/* answers: INVALID_VALUE */
	unsigned other[RACE_THREADS];	/* any other answer */
};

struct race_arg {
	struct race *r;
	unsigned id;
};

static void
race_count(struct race *r, unsigned id, CUresult res)
{
	if (res == CUDA_SUCCESS)
		r->ok[id]++;
	else if (res == CUDA_ERROR_INVALID_VALUE)
		r->invalid[id]++;
	else
		r->other[id]++;
}

/* Every thread frees the one pointer at the same moment: one of them
 * frees it and the others are refused cleanly. */
static void *
race_free_worker(void *arg)
{
	struct race_arg *a = arg;
	struct race *r = a->r;
	unsigned i;

	if (cuCtxSetCurrent(r->ctx) != CUDA_SUCCESS)
		r->other[a->id]++;
	for (i = 0; i < r->rounds; i++) {
		pthread_barrier_wait(&r->start);
		race_count(r, a->id, cuMemFree(r->ptr));
		pthread_barrier_wait(&r->end);
	}
	return (NULL);
}

/* One thread frees a pointer while the others copy to and from it: a copy
 * in flight keeps the allocation alive, a copy after the free is refused,
 * and the free itself succeeds. */
static void *
race_copy_worker(void *arg)
{
	struct race_arg *a = arg;
	struct race *r = a->r;
	char buf[64];
	unsigned i, tries;
	CUresult res;

	memset(buf, a->id, sizeof(buf));
	if (cuCtxSetCurrent(r->ctx) != CUDA_SUCCESS)
		r->other[a->id]++;
	for (i = 0; i < r->rounds; i++) {
		pthread_barrier_wait(&r->start);
		if (a->id == 0) {
			sched_yield();
			race_count(r, 0, cuMemFree(r->ptr));
		} else {
			for (tries = 0; tries < 100000; tries++) {
				/* reads only: two writers of one memory are
				 * a race of the caller, not of the library */
				res = cuMemcpyDtoH(buf, r->ptr, sizeof(buf));
				if (res != CUDA_SUCCESS) {
					race_count(r, a->id, res);
					break;
				}
			}
			if (tries == 100000)
				r->other[a->id]++;	/* never refused */
		}
		pthread_barrier_wait(&r->end);
	}
	return (NULL);
}

/* Run the workers over `rounds` fresh pointers; the totals are returned. */
static void
fake_race_run(void *(*worker)(void *), unsigned rounds, unsigned *ok,
    unsigned *invalid, unsigned *other, unsigned *first_ok)
{
	struct race r;
	struct race_arg a[RACE_THREADS];
	pthread_t t[RACE_THREADS];
	unsigned i, round;

	memset(&r, 0, sizeof(r));
	r.rounds = rounds;
	r.ctx = make_context();
	CHECK_EQ(pthread_barrier_init(&r.start, NULL, RACE_THREADS + 1), 0);
	CHECK_EQ(pthread_barrier_init(&r.end, NULL, RACE_THREADS + 1), 0);
	for (i = 0; i < RACE_THREADS; i++) {
		a[i].r = &r;
		a[i].id = i;
		CHECK_EQ(pthread_create(&t[i], NULL, worker, &a[i]), 0);
	}
	for (round = 0; round < rounds; round++) {
		char fill[64] = { 1 };

		CHECK_EQ(cuMemAlloc(&r.ptr, 4096), CUDA_SUCCESS);
		CHECK_EQ(cuMemcpyHtoD(r.ptr, fill, sizeof(fill)), CUDA_SUCCESS);
		pthread_barrier_wait(&r.start);
		pthread_barrier_wait(&r.end);
	}
	*ok = *invalid = *other = 0;
	for (i = 0; i < RACE_THREADS; i++) {
		CHECK_EQ(pthread_join(t[i], NULL), 0);
		*ok += r.ok[i];
		*invalid += r.invalid[i];
		*other += r.other[i];
	}
	*first_ok = r.ok[0];
	pthread_barrier_destroy(&r.start);
	pthread_barrier_destroy(&r.end);
	CHECK_EQ(cuCtxDestroy(r.ctx), CUDA_SUCCESS);
}

static void
fake_free_race(unsigned rounds)
{
	unsigned ok, invalid, other, first;

	fake_race_run(race_free_worker, rounds, &ok, &invalid, &other, &first);
	/* one free per pointer, every other free refused: no other answer */
	CHECK_EQ(ok, rounds);
	CHECK_EQ(invalid, rounds * (RACE_THREADS - 1));
	CHECK_EQ(other, 0);
}

static void
fake_copy_free_race(unsigned rounds)
{
	unsigned ok, invalid, other, first;

	fake_race_run(race_copy_worker, rounds, &ok, &invalid, &other, &first);
	CHECK_EQ(first, rounds);	/* every free succeeded */
	CHECK_EQ(ok, rounds);		/* no copy answered success last */
	CHECK_EQ(invalid, rounds * (RACE_THREADS - 1));
	CHECK_EQ(other, 0);
}

/* The last release of the primary context against a retain: the memory the
 * new retain allocates is its own, and the old teardown does not free it. */
struct primary_race {
	pthread_barrier_t a, b, c;
	unsigned rounds;
	unsigned bad_release, bad_release2, bad_retain, lost, bad_free;
};

static void *
primary_releaser(void *arg)
{
	struct primary_race *p = arg;
	unsigned i;

	for (i = 0; i < p->rounds; i++) {
		pthread_barrier_wait(&p->a);
		if (cuDevicePrimaryCtxRelease(0) != CUDA_SUCCESS)
			p->bad_release++;
		pthread_barrier_wait(&p->b);
		pthread_barrier_wait(&p->c);
	}
	return (NULL);
}

static void *
primary_retainer(void *arg)
{
	struct primary_race *p = arg;
	CUcontext ctx;
	CUdeviceptr q;
	char in[32], out[32];
	unsigned i;

	memset(in, 0x5a, sizeof(in));
	for (i = 0; i < p->rounds; i++) {
		ctx = NULL;
		q = 0;
		pthread_barrier_wait(&p->a);
		if (cuDevicePrimaryCtxRetain(&ctx, 0) != CUDA_SUCCESS ||
		    cuCtxSetCurrent(ctx) != CUDA_SUCCESS ||
		    cuMemAlloc(&q, 4096) != CUDA_SUCCESS ||
		    cuMemcpyHtoD(q, in, sizeof(in)) != CUDA_SUCCESS)
			p->bad_retain++;
		pthread_barrier_wait(&p->b);
		/* the release of the other thread is done: what this thread
		 * allocated is still its own */
		memset(out, 0, sizeof(out));
		if (q == 0 || cuMemcpyDtoH(out, q, sizeof(out)) != CUDA_SUCCESS ||
		    memcmp(in, out, sizeof(in)) != 0)
			p->lost++;
		if (q == 0 || cuMemFree(q) != CUDA_SUCCESS)
			p->bad_free++;
		if (cuDevicePrimaryCtxRelease(0) != CUDA_SUCCESS)
			p->bad_release2++;
		cuCtxSetCurrent(NULL);
		pthread_barrier_wait(&p->c);
	}
	return (NULL);
}

static void
fake_primary_race(unsigned rounds)
{
	struct primary_race p;
	pthread_t rel, ret;
	CUcontext ctx;
	CUdeviceptr q;
	unsigned round, k;

	memset(&p, 0, sizeof(p));
	p.rounds = rounds;
	CHECK_EQ(pthread_barrier_init(&p.a, NULL, 3), 0);
	CHECK_EQ(pthread_barrier_init(&p.b, NULL, 3), 0);
	CHECK_EQ(pthread_barrier_init(&p.c, NULL, 3), 0);
	CHECK_EQ(pthread_create(&rel, NULL, primary_releaser, &p), 0);
	CHECK_EQ(pthread_create(&ret, NULL, primary_retainer, &p), 0);
	for (round = 0; round < rounds; round++) {
		/* the reference of this thread goes to the releaser, and
		 * the context holds memory for the teardown to free */
		CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
		CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
		for (k = 0; k < 32; k++)
			CHECK_EQ(cuMemAlloc(&q, 4096), CUDA_SUCCESS);
		cuCtxSetCurrent(NULL);
		pthread_barrier_wait(&p.a);
		pthread_barrier_wait(&p.b);
		pthread_barrier_wait(&p.c);
	}
	CHECK_EQ(pthread_join(rel, NULL), 0);
	CHECK_EQ(pthread_join(ret, NULL), 0);
	CHECK_EQ(p.bad_release, 0);
	CHECK_EQ(p.bad_release2, 0);
	CHECK_EQ(p.bad_retain, 0);
	CHECK_EQ(p.lost, 0);
	CHECK_EQ(p.bad_free, 0);
	pthread_barrier_destroy(&p.a);
	pthread_barrier_destroy(&p.b);
	pthread_barrier_destroy(&p.c);
	/* nothing is held: the next release is refused */
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_ERROR_INVALID_CONTEXT);
}

/* A primary context nobody holds is not a context: its device and provider
 * are not given out, and the reason says so. */
static void
fake_primary_zero_references(void)
{
	CUcontext ctx = NULL;

	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK(cuda_registry_context_device(ctx) != NULL);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	cuda_reason_clear();
	CHECK(cuda_registry_context_device(ctx) == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "cuDevicePrimaryCtxRetain") != NULL);
	cuda_reason_clear();
	CHECK(cuda_registry_context_provider(ctx) == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "cuDevicePrimaryCtxRetain") != NULL);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_ERROR_INVALID_CONTEXT);
	/* the next retain gives it life again */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK(cuda_registry_context_device(ctx) != NULL);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
}

static void
fake_free_race_cycle(void)
{
	fake_free_race(8);
}

static void
fake_copy_free_race_cycle(void)
{
	fake_copy_free_race(8);
}

static void
fake_primary_race_cycle(void)
{
	fake_primary_race(8);
}


/* ---- a call held in flight: the deterministic side of the races --------- */

/* The fake memory calls this hook when a read, a write or a free starts.  The
 * first call of the armed kind waits until the test lets it go, so a copy or
 * a free is in flight for as long as the test wants. */
static struct {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	int op;			/* the kind that waits */
	int armed;		/* the next call of that kind waits */
	int entered;		/* a call waits now */
	int open;		/* let it go */
} gate = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0, 0 };

static void
gate_hook(int op, void *user)
{
	(void)user;
	pthread_mutex_lock(&gate.lock);
	if (gate.armed && op == gate.op) {
		gate.armed = 0;
		gate.entered = 1;
		pthread_cond_broadcast(&gate.cond);
		while (!gate.open)
			pthread_cond_wait(&gate.cond, &gate.lock);
	}
	pthread_mutex_unlock(&gate.lock);
}

static void
gate_arm(int op)
{
	pthread_mutex_lock(&gate.lock);
	gate.op = op;
	gate.armed = 1;
	gate.entered = 0;
	gate.open = 0;
	pthread_mutex_unlock(&gate.lock);
	cuda_fake_set_hook(gate_hook, NULL);
}

static void
gate_wait_entered(void)
{
	pthread_mutex_lock(&gate.lock);
	while (!gate.entered)
		pthread_cond_wait(&gate.cond, &gate.lock);
	pthread_mutex_unlock(&gate.lock);
}

static void
gate_open(void)
{
	pthread_mutex_lock(&gate.lock);
	gate.open = 1;
	pthread_cond_broadcast(&gate.cond);
	pthread_mutex_unlock(&gate.lock);
	cuda_fake_set_hook(NULL, NULL);
}

/* One call on a thread of its own: the context is the one of the test. */
struct held {
	pthread_t thread;
	CUcontext ctx;
	int what;
	CUdeviceptr dptr;
	void *host;
	atomic_int done;
	atomic_int tid;		/* the kernel thread id, once the thread runs */
	CUresult result;
};

enum { HELD_DTOH, HELD_HTOD, HELD_FREE, HELD_FREEHOST, HELD_RELEASE,
    HELD_RETAIN };

static void *
held_run(void *arg)
{
	struct held *h = arg;
	char buf[64] = { 0 };

	if (h->what != HELD_RELEASE && h->what != HELD_RETAIN)
		(void)cuCtxSetCurrent(h->ctx);
	switch (h->what) {
	case HELD_DTOH:
		h->result = cuMemcpyDtoH(buf, h->dptr, sizeof(buf));
		break;
	case HELD_HTOD:
		h->result = cuMemcpyHtoD(h->dptr, h->host, sizeof(buf));
		break;
	case HELD_FREE:
		h->result = cuMemFree(h->dptr);
		break;
	case HELD_FREEHOST:
		h->result = cuMemFreeHost(h->host);
		break;
	case HELD_RETAIN:
		/* the cancellation may land at any point once it is enabled */
		(void)pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, NULL);
		atomic_store(&h->tid, (int)pthread_getthreadid_np());
		h->result = cuDevicePrimaryCtxRetain(&h->ctx, 0);
		break;
	case HELD_RELEASE:
		h->result = cuDevicePrimaryCtxRelease(0);
		break;
	}
	atomic_store(&h->done, 1);
	return (NULL);
}

static void
held_start(struct held *h, CUcontext ctx, int what, CUdeviceptr dptr,
    void *host)
{
	memset(h, 0, sizeof(*h));
	h->ctx = ctx;
	h->what = what;
	h->dptr = dptr;
	h->host = host;
	CHECK_EQ(pthread_create(&h->thread, NULL, held_run, h), 0);
}

/* Not done within the time a free needs when nothing holds it back (it takes
 * microseconds: a call that waits for nobody is done long before this). */
static void
held_still_waiting(struct held *h)
{
	usleep(150 * 1000);
	CHECK_EQ(atomic_load(&h->done), 0);
}

/* The thread of a held call is asleep in the kernel on a user mutex or
 * condition: it is inside the call and blocked, not on its way to it.  The
 * kernel says so (the state and the wait message of the thread), so there is
 * no window in which a cancel can land before the call.  Bounded: a thread
 * that never blocks fails the check. */
static void
held_wait_blocked(struct held *h)
{
	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID | KERN_PROC_INC_THREAD,
	    getpid() };
	int blocked = 0, i;

	for (i = 0; i < 10000 && !blocked; i++) {
		size_t len = 0, n, k;
		struct kinfo_proc *kp;
		int tid = atomic_load(&h->tid);

		if (tid != 0 && sysctl(mib, 4, NULL, &len, NULL, 0) == 0 &&
		    (kp = malloc(len * 2)) != NULL) {
			len *= 2;
			if (sysctl(mib, 4, kp, &len, NULL, 0) == 0) {
				n = len / sizeof(*kp);
				for (k = 0; k < n; k++)
					if (kp[k].ki_tid == tid &&
					    kp[k].ki_stat == SSLEEP &&
					    (strncmp(kp[k].ki_wmesg, "umtx", 4) == 0 ||
					    strncmp(kp[k].ki_wmesg, "uwait", 5) == 0))
						blocked = 1;
			}
			free(kp);
		}
		if (!blocked)
			usleep(1000);
	}
	CHECK(blocked);
	CHECK_EQ(atomic_load(&h->done), 0);
}

/* A copy in flight keeps the memory it uses alive: the free of that memory
 * waits for the copy.  The copy is held in the fake memory (a read, or a
 * write), and the free is of the device memory or of the host buffer. */
static void
fake_free_waits(int op, int copy_what, int free_what)
{
	CUcontext ctx = make_context();
	CUdeviceptr p = 0;
	void *h = NULL;
	struct held copy, fr;

	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&h, 4096, 0), CUDA_SUCCESS);
	gate_arm(op);
	held_start(&copy, ctx, copy_what, p, h);
	gate_wait_entered();
	held_start(&fr, ctx, free_what, p, h);
	held_still_waiting(&fr);
	gate_open();
	CHECK_EQ(pthread_join(copy.thread, NULL), 0);
	CHECK_EQ(pthread_join(fr.thread, NULL), 0);
	CHECK_EQ(copy.result, CUDA_SUCCESS);
	CHECK_EQ(fr.result, CUDA_SUCCESS);
	/* what the free left is the other allocation; a copy that starts
	 * after the free of the device memory is refused */
	if (free_what == HELD_FREE) {
		CHECK_EQ(cuMemcpyDtoH(h, p, 1), CUDA_ERROR_INVALID_VALUE);
		CHECK_EQ(cuMemFreeHost(h), CUDA_SUCCESS);
	} else {
		CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	}
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* A free that is out of the registry and not done holds the teardown of the
 * context back: the provider's context is not destroyed under it. */
static void
fake_teardown_waits_for_free(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0;
	struct held fr, rel;

	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_FREE);
	held_start(&fr, ctx, HELD_FREE, p, NULL);
	gate_wait_entered();
	held_start(&rel, ctx, HELD_RELEASE, 0, NULL);
	held_still_waiting(&rel);
	gate_open();
	CHECK_EQ(pthread_join(fr.thread, NULL), 0);
	CHECK_EQ(pthread_join(rel.thread, NULL), 0);
	CHECK_EQ(fr.result, CUDA_SUCCESS);
	CHECK_EQ(rel.result, CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
}

/* A thread cancelled while its free waits does not leave the registry
 * locked: the next call works. */
static void
fake_cancel_while_waiting(void)
{
	CUcontext ctx = make_context();
	CUdeviceptr p = 0, q = 0;
	struct held copy, fr;

	alarm(60);	/* a registry left locked is a hang: fail, do not wait */
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_READ);
	held_start(&copy, ctx, HELD_DTOH, p, NULL);
	gate_wait_entered();
	held_start(&fr, ctx, HELD_FREE, p, NULL);
	held_still_waiting(&fr);
	CHECK_EQ(pthread_cancel(fr.thread), 0);
	gate_open();
	CHECK_EQ(pthread_join(copy.thread, NULL), 0);
	CHECK_EQ(pthread_join(fr.thread, NULL), 0);
	CHECK_EQ(cuMemAlloc(&q, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(q), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	alarm(0);
}

/* A thread cancelled inside a call that holds a reference, or has taken an
 * allocation out of the registry, is cancelled when the call is done: the
 * reference is released, the allocation freed, and the teardown goes on. */
static void
fake_cancel_inside_call(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0, q = 0;
	struct held copy, fr, rel;

	alarm(60);
	/* a copy cancelled while it holds its reference */
	ctx = make_context();
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_READ);
	held_start(&copy, ctx, HELD_DTOH, p, NULL);
	gate_wait_entered();
	CHECK_EQ(pthread_cancel(copy.thread), 0);
	gate_open();
	CHECK_EQ(pthread_join(copy.thread, NULL), 0);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);	/* no busy count is left */
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	/* a free cancelled after it took the allocation out, and the release
	 * of the last primary reference cancelled in its teardown */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&q, 4096), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_FREE);
	held_start(&fr, ctx, HELD_FREE, p, NULL);
	gate_wait_entered();
	CHECK_EQ(pthread_cancel(fr.thread), 0);
	held_start(&rel, ctx, HELD_RELEASE, 0, NULL);
	CHECK_EQ(pthread_cancel(rel.thread), 0);
	gate_open();
	CHECK_EQ(pthread_join(fr.thread, NULL), 0);
	CHECK_EQ(pthread_join(rel.thread, NULL), 0);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	/* the device is not left closing: a retain goes through */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(p), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	alarm(0);
}

/* A retain cancelled while it waits for the teardown of the last release
 * leaves the registry lock free: the next retain and release go through.
 * The cancel is acted on when the call is done (the gate is opened after it).
 * The retain thread is known to be in the call before it is cancelled (the
 * kernel shows it asleep on a user lock, held_wait_blocked), so the guard defers
 * the cancel to the end of the call: the retain took its reference and the
 * thread dies with it.  Exactly two references are left, that one and the
 * one of the retain below, and the balance drains exactly two. */
static void
fake_cancel_retain_waiting(void)
{
	CUcontext ctx = NULL;
	CUdeviceptr p = 0;
	struct held rel, ret;
	unsigned drained;

	/* the name is printed first: an alarm ends the run without a report */
	fprintf(stderr, "robust_test: fake_cancel_retain_waiting\n");
	alarm(60);	/* a lock left held is a hang: fail, do not wait */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&p, 4096), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	gate_arm(CUDA_FAKE_OP_FREE);
	held_start(&rel, ctx, HELD_RELEASE, 0, NULL);
	gate_wait_entered();		/* the teardown is open: closing */
	held_start(&ret, ctx, HELD_RETAIN, 0, NULL);
	held_wait_blocked(&ret);	/* inside the retain, in its wait */
	CHECK_EQ(pthread_cancel(ret.thread), 0);
	gate_open();
	CHECK_EQ(pthread_join(rel.thread, NULL), 0);
	CHECK_EQ(pthread_join(ret.thread, NULL), 0);
	CHECK_EQ(rel.result, CUDA_SUCCESS);
	/* the lock is free and the device is not closing */
	CHECK_EQ(cuDevicePrimaryCtxRetain(&ctx, 0), CUDA_SUCCESS);
	for (drained = 0; drained < 4 &&
	    cuDevicePrimaryCtxRelease(0) == CUDA_SUCCESS; drained++)
		;
	CHECK_EQ(drained, 2);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_ERROR_INVALID_CONTEXT);
	alarm(0);
}

/* The review findings, all or one by name (a run of one is the red-green
 * evidence of that finding). */
static unsigned review_ran;

static int
review_wants(const char *only, const char *name)
{
	int yes = only == NULL || strcmp(only, name) == 0;

	if (yes)
		review_ran++;
	return (yes);
}

static void
fake_review_findings(const char *only)
{
	if (review_wants(only, "image"))
		fake_image_bounds();
	if (review_wants(only, "image"))
		leak_check("image bounds cycle", fake_image_bounds, NULL);
	if (review_wants(only, "zero"))
		fake_primary_zero_references();
	if (review_wants(only, "free")) {
		fake_free_race(RACE_ROUNDS);
		leak_check("racing free cycle", fake_free_race_cycle, NULL);
	}
	if (review_wants(only, "copy")) {
		fake_copy_free_race(RACE_ROUNDS);
		leak_check("copy against free cycle", fake_copy_free_race_cycle,
		    NULL);
	}
	if (review_wants(only, "held")) {
		fake_free_waits(CUDA_FAKE_OP_READ, HELD_DTOH, HELD_FREE);
		fake_free_waits(CUDA_FAKE_OP_WRITE, HELD_HTOD, HELD_FREEHOST);
		fake_teardown_waits_for_free();
		fake_cancel_while_waiting();
		fake_cancel_inside_call();
		fake_cancel_retain_waiting();
	}
	/* the retain cancel alone: the run of one test, named in its output */
	if (review_wants(only, "retain") && only != NULL)
		fake_cancel_retain_waiting();
	if (review_wants(only, "primary")) {
		fake_primary_race(RACE_ROUNDS);
		leak_check("primary release against retain cycle",
		    fake_primary_race_cycle, NULL);
	}
}

static int
test_fake(void)
{
	leak_counters_work();
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	fake_bad_handles();
	fake_double_free();
	fake_use_after_destroy();
	fake_cross_context();
	fake_threads();
	fake_threads_contexts();
	fake_review_findings(NULL);
	leak_check("fake cycle", fake_cycle, NULL);
	leak_check("fake abandoned cycle", fake_cycle_abandoned, NULL);
	return (0);
}

/* ---- the nvrm launch ops against a scripted compute interface ---------- */

/* The scripted interface of libnvrm, made safe for threads: the counters
 * and the "memory" of the queues and kernels are under one mutex. */
static pthread_mutex_t sc_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
	unsigned opens, closes, kernels, destroyed, launches, waits;
	unsigned live_queues, live_kernels, bad;
	unsigned launched_by_queue[64];
	int fail_launch;
	int slow;
} sc;

struct sc_queue {
	unsigned id;
	unsigned in_use;	/* threads inside a call of the queue */
	int closed;
};
struct sc_kernel {
	struct sc_queue *q;
	int destroyed;
};

static int
sc_open(nvrm_client *cl, const nvrm_device *dev, nvrm_compute **cp)
{
	struct sc_queue *q = calloc(1, sizeof(*q));

	(void)cl;
	(void)dev;
	if (q == NULL)
		return (NVRM_E_NOMEM);
	pthread_mutex_lock(&sc_lock);
	q->id = sc.opens++;
	sc.live_queues++;
	pthread_mutex_unlock(&sc_lock);
	*cp = (nvrm_compute *)q;
	return (NVRM_OK);
}

static int
sc_close(nvrm_compute *c)
{
	struct sc_queue *q = (struct sc_queue *)c;

	pthread_mutex_lock(&sc_lock);
	sc.closes++;
	sc.live_queues--;
	if (q->in_use != 0 || q->closed)
		sc.bad++;
	q->closed = 1;
	pthread_mutex_unlock(&sc_lock);
	free(q);
	return (NVRM_OK);
}

static int
sc_kernel_create(nvrm_compute *c, const nvrm_compute_kernel_params *p,
    nvrm_compute_kernel **kp)
{
	struct sc_kernel *k;

	if (p->size != sizeof(*p))
		sc.bad++;
	k = calloc(1, sizeof(*k));
	if (k == NULL)
		return (NVRM_E_NOMEM);
	k->q = (struct sc_queue *)c;
	pthread_mutex_lock(&sc_lock);
	sc.kernels++;
	sc.live_kernels++;
	pthread_mutex_unlock(&sc_lock);
	*kp = (nvrm_compute_kernel *)k;
	return (NVRM_OK);
}

static int
sc_kernel_destroy(nvrm_compute_kernel *kk)
{
	struct sc_kernel *k = (struct sc_kernel *)kk;

	pthread_mutex_lock(&sc_lock);
	sc.destroyed++;
	sc.live_kernels--;
	if (k->destroyed || k->q->closed)
		sc.bad++;
	k->destroyed = 1;
	pthread_mutex_unlock(&sc_lock);
	free(k);
	return (NVRM_OK);
}

static int
sc_launch(nvrm_compute *c, nvrm_compute_kernel *kk,
    const nvrm_compute_launch_params *p)
{
	struct sc_queue *q = (struct sc_queue *)c;
	struct sc_kernel *k = (struct sc_kernel *)kk;
	int rc;

	pthread_mutex_lock(&sc_lock);
	if (q->closed || k->q != q || p->size != sizeof(*p))
		sc.bad++;
	q->in_use++;
	sc.launches++;
	if (q->id < 64)
		sc.launched_by_queue[q->id]++;
	rc = sc.fail_launch;
	pthread_mutex_unlock(&sc_lock);
	if (sc.slow)
		usleep(100);
	pthread_mutex_lock(&sc_lock);
	q->in_use--;
	pthread_mutex_unlock(&sc_lock);
	return (rc);
}

static int
sc_wait(nvrm_compute *c, uint64_t timeout_ns)
{
	struct sc_queue *q = (struct sc_queue *)c;

	(void)timeout_ns;
	pthread_mutex_lock(&sc_lock);
	if (q->closed)
		sc.bad++;
	sc.waits++;
	pthread_mutex_unlock(&sc_lock);
	return (NVRM_OK);
}

static const char *
sc_errmsg(const nvrm_compute *c)
{
	(void)c;
	return ("");
}

static const cuda_nvrm_compute_api scripted = {
	.open = sc_open, .close = sc_close, .kernel_create = sc_kernel_create,
	.kernel_destroy = sc_kernel_destroy, .launch = sc_launch,
	.wait = sc_wait, .errmsg = sc_errmsg
};

static struct {
	const cuda_launch_ops *ops;
	cuda_ptx_info info;
	cuda_code code;
	cuda_module_image image;
} nv;

static void
nv_setup(void)
{
	nv.ops = cuda_nvrm_test_launch_ops();
	CHECK(nv.ops != NULL && nv.ops->needs_code == 1);
	nv_image_make(&nv.info, &nv.code, &nv.image, kernel_ptx, nv_answer);
	cudaNvrmBindComputeApi(&scripted);
}

/* The request of one launch of entry 0: one thread, params as given. */
static void
nv_request(cuda_launch_request *req, const void *params, size_t bytes)
{
	memset(req, 0, sizeof(*req));
	req->entry = &nv.info.entries[0];
	req->grid[0] = req->grid[1] = req->grid[2] = 1;
	req->block[0] = req->block[1] = req->block[2] = 1;
	req->params = params;
	req->param_bytes = bytes;
}

static void
nv_teardown(void)
{
	cuda_ptx_free(&nv.info);
	cuda_code_free(&nv.code);
}

static unsigned
sc_held(void)
{
	unsigned n;

	pthread_mutex_lock(&sc_lock);
	n = sc.live_queues + sc.live_kernels;
	pthread_mutex_unlock(&sc_lock);
	return (n);
}

struct nv_worker {
	void *ctx;
	pthread_t thread;
	unsigned ok, bad;
	unsigned launches;
	int load_only;
};

static void *
nv_launcher(void *arg)
{
	struct nv_worker *w = arg;
	cuda_launch_request req;
	unsigned char params[12];
	void *mod = NULL;
	unsigned i;

	memset(params, 0, sizeof(params));
	if (nv.ops->module_load(w->ctx, &nv.image, &mod) != CUDA_SUCCESS) {
		w->bad++;
		return (NULL);
	}
	nv_request(&req, params, sizeof(params));
	for (i = 0; i < w->launches; i++) {
		if (nv.ops->launch(w->ctx, mod, &req) == CUDA_SUCCESS)
			w->ok++;
		else
			w->bad++;
	}
	if (nv.ops->module_unload(mod) != CUDA_SUCCESS)
		w->bad++;
	return (NULL);
}

static void
sc_reset(void)
{
	pthread_mutex_lock(&sc_lock);
	memset(&sc, 0, sizeof(sc));
	pthread_mutex_unlock(&sc_lock);
}

/* NTHREADS threads load a module, launch and unload on ONE context: the
 * queue of the context is opened once, however the loads interleave. */
static void
nv_shared_context(void)
{
	struct nv_worker w[NTHREADS];
	void *ctx = NULL;
	unsigned i;

	sc_reset();
	sc.slow = 1;
	CHECK_EQ(cuda_nvrm_test_context(&ctx), CUDA_SUCCESS);
	memset(w, 0, sizeof(w));
	for (i = 0; i < NTHREADS; i++) {
		w[i].ctx = ctx;
		w[i].launches = LAUNCHES / 4;
		CHECK_EQ(pthread_create(&w[i].thread, NULL, nv_launcher,
		    &w[i]), 0);
	}
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(pthread_join(w[i].thread, NULL), 0);
		CHECK_EQ(w[i].ok, LAUNCHES / 4);
		CHECK_EQ(w[i].bad, 0);
	}
	CHECK_EQ(sc.launches, NTHREADS * (LAUNCHES / 4));
	CHECK_EQ(sc.waits, sc.launches);
	CHECK_EQ(sc.kernels, NTHREADS);
	CHECK_EQ(sc.destroyed, NTHREADS);
	/* one queue for the context, not one per racing load */
	CHECK_EQ(sc.opens, 1);
	CHECK_EQ(cuda_nvrm_test_destroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(sc.closes, sc.opens);
	CHECK_EQ(sc.live_queues, 0);
	CHECK_EQ(sc.live_kernels, 0);
	CHECK_EQ(sc.bad, 0);
}

/* One context per thread: each has its queue, no launch reaches another's. */
static void
nv_separate_contexts(void)
{
	struct nv_worker w[NTHREADS];
	unsigned i;

	sc_reset();
	memset(w, 0, sizeof(w));
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(cuda_nvrm_test_context(&w[i].ctx), CUDA_SUCCESS);
		w[i].launches = LAUNCHES;
		CHECK_EQ(pthread_create(&w[i].thread, NULL, nv_launcher,
		    &w[i]), 0);
	}
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(pthread_join(w[i].thread, NULL), 0);
		CHECK_EQ(w[i].ok, LAUNCHES);
		CHECK_EQ(w[i].bad, 0);
		CHECK_EQ(cuda_nvrm_test_destroy(w[i].ctx), CUDA_SUCCESS);
	}
	CHECK_EQ(sc.opens, NTHREADS);
	CHECK_EQ(sc.closes, NTHREADS);
	for (i = 0; i < NTHREADS; i++)
		CHECK_EQ(sc.launched_by_queue[i], LAUNCHES);
	CHECK_EQ(sc.live_queues + sc.live_kernels, 0);
	CHECK_EQ(sc.bad, 0);
}

/* A failing launch from several threads at once: every thread sees its own
 * error and the queue is still usable. */
static void
nv_errors_threads(void)
{
	struct nv_worker w[NTHREADS];
	void *ctx = NULL;
	unsigned i;

	sc_reset();
	sc.fail_launch = NVRM_E_LOST;
	CHECK_EQ(cuda_nvrm_test_context(&ctx), CUDA_SUCCESS);
	memset(w, 0, sizeof(w));
	for (i = 0; i < NTHREADS; i++) {
		w[i].ctx = ctx;
		w[i].launches = 50;
		CHECK_EQ(pthread_create(&w[i].thread, NULL, nv_launcher,
		    &w[i]), 0);
	}
	for (i = 0; i < NTHREADS; i++) {
		CHECK_EQ(pthread_join(w[i].thread, NULL), 0);
		CHECK_EQ(w[i].ok, 0);
		CHECK_EQ(w[i].bad, 50);
	}
	sc.fail_launch = 0;
	CHECK_EQ(cuda_nvrm_test_destroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(sc.live_queues + sc.live_kernels, 0);
	CHECK_EQ(sc.bad, 0);
}

/* Bad handles and a stale context on the launch ops. */
static void
nv_misuse(void)
{
	cuda_launch_request req;
	unsigned char params[12] = { 0 };
	void *ctx = NULL, *ctx2 = NULL, *mod = NULL;
	void *other_mod = NULL;

	sc_reset();
	CHECK_EQ(cuda_nvrm_test_context(&ctx), CUDA_SUCCESS);
	CHECK_EQ(cuda_nvrm_test_context(&ctx2), CUDA_SUCCESS);
	CHECK_EQ(nv.ops->module_load(ctx, &nv.image, &mod), CUDA_SUCCESS);
	nv_request(&req, params, sizeof(params));
	/* no module, no context, no request, an entry the module lacks */
	CHECK(nv.ops->launch(ctx, NULL, &req) != CUDA_SUCCESS);
	CHECK(nv.ops->launch(NULL, mod, &req) != CUDA_SUCCESS);
	CHECK(nv.ops->launch(ctx, mod, NULL) != CUDA_SUCCESS);
	CHECK(nv.ops->module_unload(NULL) != CUDA_SUCCESS);
	req.entry = &nv.info.entries[0] + 1;
	CHECK(nv.ops->launch(ctx, mod, &req) != CUDA_SUCCESS);
	req.entry = &nv.info.entries[0];
	CHECK_EQ(nv.ops->launch(ctx, mod, &req), CUDA_SUCCESS);
	CHECK_EQ(nv.ops->module_load(ctx2, &nv.image, &other_mod), CUDA_SUCCESS);
	CHECK_EQ(nv.ops->module_unload(other_mod), CUDA_SUCCESS);
	CHECK_EQ(nv.ops->module_unload(mod), CUDA_SUCCESS);
	CHECK_EQ(cuda_nvrm_test_destroy(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuda_nvrm_test_destroy(ctx2), CUDA_SUCCESS);
	CHECK_EQ(sc.live_queues + sc.live_kernels, 0);
}

static void
nv_cycle(void)
{
	void *ctx = NULL, *mod = NULL;
	cuda_launch_request req;
	unsigned char params[12] = { 0 };

	if (cuda_nvrm_test_context(&ctx) != CUDA_SUCCESS) {
		CHECK(0);
		return;
	}
	CHECK_EQ(nv.ops->module_load(ctx, &nv.image, &mod), CUDA_SUCCESS);
	nv_request(&req, params, sizeof(params));
	CHECK_EQ(nv.ops->launch(ctx, mod, &req), CUDA_SUCCESS);
	/* a launch that the queue refuses, and a module left loaded: the
	 * context takes the kernels with it */
	sc.fail_launch = NVRM_E_LOST;
	CHECK(nv.ops->launch(ctx, mod, &req) != CUDA_SUCCESS);
	sc.fail_launch = 0;
	CHECK_EQ(nv.ops->module_unload(mod), CUDA_SUCCESS);
#ifndef ROBUST_MUTANT_NOCLOSE	/* the mutant never closes the context */
	CHECK_EQ(cuda_nvrm_test_destroy(ctx), CUDA_SUCCESS);
#endif
}

static int
test_nvrm(void)
{
	nv_setup();
	nv_shared_context();
	nv_separate_contexts();
	nv_errors_threads();
	nv_misuse();
	sc_reset();
	leak_check("nvrm cycle", nv_cycle, sc_held);
	CHECK_EQ(sc.bad, 0);
	CHECK_EQ(sc.opens, sc.closes);
	CHECK_EQ(sc.kernels, sc.destroyed);
	nv_teardown();
	return (0);
}

int
main(int argc, char **argv)
{
	const char *which = argc > 1 ? argv[1] : "all";
	int all = strcmp(which, "all") == 0;

	if (strncmp(which, "review-", 7) == 0) {
		static const char *const names[] = { "image", "zero", "free",
		    "copy", "held", "primary", "retain" };
		unsigned i;

		for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
			if (strcmp(which + 7, names[i]) == 0)
				break;
		if (i == sizeof(names) / sizeof(names[0])) {
			fprintf(stderr, "usage: robust_test fake | nvrm | all | "
			    "review-image | review-zero | review-free | "
			    "review-copy | review-held | review-primary | "
			    "review-retain\n");
			return (2);
		}
		CHECK_EQ(cuInit(0), CUDA_SUCCESS);
		fake_review_findings(which + 7);
		if (review_ran == 0) {
			fprintf(stderr, "robust_test: %s ran nothing\n", which);
			return (2);
		}
		return (t_done("robust_test"));
	}
	if (!all && strcmp(which, "fake") != 0 && strcmp(which, "nvrm") != 0) {
		fprintf(stderr, "usage: robust_test fake|nvrm|all|review-NAME (see the header)\n");
		return (2);
	}
	if (all || strcmp(which, "fake") == 0)
		test_fake();
	if (all || strcmp(which, "nvrm") == 0)
		test_nvrm();
	return (t_done("robust_test"));
}
