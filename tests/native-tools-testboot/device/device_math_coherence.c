/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * device_math_coherence.c - the exercises of device_math that run the CPU and
 * the GPU on the same memory at once.  They can fail only on a card:
 *
 *   sysatomic  the CPU and the GPU add to one counter in pinned host memory,
 *              the GPU with atom.sys.global.add, the CPU with an atomic add;
 *              no update may be lost.
 *   sysflag    a flag and its data in both directions, many rounds: the CPU
 *              writes the data and then the flag with release, the GPU reads
 *              the flag with ld.acquire.sys and then the data, and back.  A
 *              round that sees the flag and an old value of its data is a
 *              stale read; one that never sees the flag is a timeout.
 *
 * The rows (ptx-0117 sysatomic, ptx-0072 and ptx-0076 sysflag) are in the manifest and
 * pending in coverage_test.py until a boot runs them.
 */
#include <cuda.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "device_math.h"

enum {
	GPU_THREADS = 256,		/* one block of the counter kernel */
	GPU_ADDS = 1000,		/* adds of every GPU thread */
	CPU_ADDS = 256000,		/* adds of the CPU thread */
	ROUNDS = 20000,			/* rounds of the flag exchange */
	GPU_SPIN_LIMIT = 1 << 26,	/* polls of the GPU before it gives up */
	CPU_WAIT_SECONDS = 20,		/* the CPU waits this long for the GPU */
	LINE = 128,			/* a cache line of its own for each word */
	AREA_BYTES = 4 * LINE,
	RESULT_WORDS = 2,
	PTX_BYTES = 4096
};

/* The words of the exchange area: data and flag of each direction, a line each. */
#define DATA_TO_GPU 0
#define FLAG_TO_GPU (LINE / sizeof(uint32_t))
#define DATA_TO_CPU (2 * LINE / sizeof(uint32_t))
#define FLAG_TO_CPU (3 * LINE / sizeof(uint32_t))

static const char ptx_text[] =
    ".version 8.8\n.target sm_120\n.address_size 64\n"
    /* count: every thread adds one, n times, at the scope of the system */
    ".visible .entry count(.param .u64 ctr, .param .u32 n) {\n"
    ".reg .b64 %c; .reg .b32 %n; .reg .b32 %i; .reg .b32 %old; .reg .pred %p;\n"
    "ld.param.u64 %c,[ctr]; ld.param.u32 %n,[n]; mov.u32 %i,0;\n"
    "again: setp.ge.u32 %p,%i,%n; @%p bra done;\n"
    "atom.sys.global.add.u32 %old,[%c],1; add.u32 %i,%i,1; bra again;\n"
    "done: ret; }\n"
    /* exchange: one thread; waits for the flag of round i with an acquire load */
    ".visible .entry exchange(.param .u64 area, .param .u32 rounds, .param .u64 res, .param .u32 limit) {\n"
    ".reg .b64 %a; .reg .b64 %r; .reg .b32 %rounds; .reg .b32 %limit; .reg .b32 %i; .reg .b32 %f; .reg .b32 %d;\n"
    ".reg .b32 %spin; .reg .b32 %stale; .reg .b32 %late; .reg .pred %p; .reg .pred %q;\n"
    "ld.param.u64 %a,[area]; ld.param.u32 %rounds,[rounds]; ld.param.u64 %r,[res]; ld.param.u32 %limit,[limit];\n"
    "mov.u32 %i,1; mov.u32 %stale,0; mov.u32 %late,0;\n"
    "round: setp.gt.u32 %p,%i,%rounds; @%p bra finish;\n"
    "mov.u32 %spin,0;\n"
    "wait: ld.acquire.sys.global.u32 %f,[%a+128]; setp.eq.u32 %q,%f,%i; @%q bra got;\n"
    "add.u32 %spin,%spin,1; setp.lt.u32 %q,%spin,%limit; @%q bra wait;\n"
    "add.u32 %late,%late,1; bra finish;\n"
    "got: ld.global.u32 %d,[%a]; setp.ne.u32 %q,%d,%i; @%q add.u32 %stale,%stale,1;\n"
    "st.global.u32 [%a+256],%i; st.release.sys.global.u32 [%a+384],%i;\n"
    "add.u32 %i,%i,1; bra round;\n"
    "finish: st.global.u32 [%r],%stale; st.global.u32 [%r+4],%late; ret; }\n";

struct shared_run {
	_Atomic uint32_t *area;		/* the words of the exchange area, host side */
	_Atomic uint32_t *counter;
	_Atomic int cancel;		/* the exercise is ending: the worker stops waiting and returns */
	int cpu_stale;
	int cpu_late;
};

/*
 * A faulty exercise, to test its failure paths: DEVICE_COHERENCE_FAULT names where the fault is made, in this program and not in the
 * library (a launch with an empty grid, which the driver refuses; a thread that cannot be started).  The failure paths release
 * everything and never leave the worker running; the test that sets the variable shows they do.
 */
#define FAULT_LAUNCH "launch"
#define FAULT_THREAD "thread"

static int
fault(const char *where)
{
	const char *named = getenv("DEVICE_COHERENCE_FAULT");

	return (named != NULL && strcmp(named, where) == 0);
}

/* The worker threads that run and have not returned: an exercise that ends with one alive has left its data to a thread. */
static _Atomic int workers_live;

/* What an exercise holds, so that the one way out can let all of it go in the order it was made. */
struct session {
	CUcontext ctx;
	CUmodule module;
	CUdeviceptr dev, res;
	void *host;
	int have_ctx, have_module, have_host, have_res;
	struct shared_run run;
	pthread_t cpu;
	int started;			/* the worker thread runs and has not been joined */
};

/* One call of the driver: the line CHECK prints, and nonzero when the call failed. */
static int
step(CUresult result, const char *what)
{
	const char *name = "unknown";

	cuGetErrorName(result, &name);
	printf("%s: %s\n", what, name);
	return (result != CUDA_SUCCESS);
}
#define STEP(call) step((call), #call)

static int
wait_for(struct shared_run *run, _Atomic uint32_t *word, uint32_t want)
{
	struct timespec start, now;

	clock_gettime(CLOCK_MONOTONIC, &start);
	while (atomic_load_explicit(word, memory_order_acquire) != want) {
		if (atomic_load_explicit(&run->cancel, memory_order_acquire))
			return (0);
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (now.tv_sec - start.tv_sec > CPU_WAIT_SECONDS)
			return (0);
	}
	return (1);
}

static void *
cpu_adds(void *arg)
{
	struct shared_run *run = arg;

	atomic_fetch_add(&workers_live, 1);
	for (int i = 0; i < CPU_ADDS; i++)
		atomic_fetch_add_explicit(run->counter, 1, memory_order_relaxed);
	atomic_fetch_sub(&workers_live, 1);
	return (NULL);
}

static void *
cpu_exchange(void *arg)
{
	struct shared_run *run = arg;

	atomic_fetch_add(&workers_live, 1);
	for (uint32_t i = 1; i <= ROUNDS; i++) {
		atomic_store_explicit(&run->area[DATA_TO_GPU], i, memory_order_relaxed);
		atomic_store_explicit(&run->area[FLAG_TO_GPU], i, memory_order_release);
		if (!wait_for(run, &run->area[FLAG_TO_CPU], i)) {
			run->cpu_late++;
			break;
		}
		if (atomic_load_explicit(&run->area[DATA_TO_CPU], memory_order_relaxed) != i)
			run->cpu_stale++;
	}
	atomic_fetch_sub(&workers_live, 1);
	return (NULL);
}

/* The module and a pinned block both sides see, with the device address of it. */
static int
setup(struct session *s)
{
	CUdevice device;

	if (STEP(cuInit(0)) || STEP(cuDeviceGet(&device, 0)) || STEP(cuCtxCreate(&s->ctx, 0, device)))
		return (1);
	s->have_ctx = 1;
	if (STEP(cuModuleLoadData(&s->module, ptx_text)))
		return (1);
	s->have_module = 1;
	if (STEP(cuMemHostAlloc(&s->host, AREA_BYTES, CU_MEMHOSTALLOC_DEVICEMAP)))
		return (1);
	s->have_host = 1;
	memset(s->host, 0, AREA_BYTES);
	return (STEP(cuMemHostGetDevicePointer(&s->dev, s->host, 0)));
}

/* Start the worker of the exercise: 0 started, 1 not. */
static int
start_worker(struct session *s, void *(*work)(void *))
{
	if (fault(FAULT_THREAD) || pthread_create(&s->cpu, NULL, work, &s->run) != 0) {
		printf("the CPU thread could not be started\n");
		return (1);
	}
	s->started = 1;
	return (0);
}

/* The launch of one block of this many threads; the grid is empty when the launch is the fault of the test. */
static int
launch(CUfunction fn, unsigned threads, void **params)
{
	unsigned grid = fault(FAULT_LAUNCH) ? 0 : 1;

	return (STEP(cuLaunchKernel(fn, grid, 1, 1, threads, 1, 1, 0, NULL, params, NULL)));
}

/*
 * The one way out of an exercise: the worker is told to stop and is joined while the frame of its data is still there, then the
 * allocations, the module and the context go, in the reverse order of their making.  The errors of the releases are shown, and the
 * first one fails the exercise.
 */
static int
teardown(struct session *s)
{
	int bad = 0;

	if (s->started) {
		atomic_store_explicit(&s->run.cancel, 1, memory_order_release);
		pthread_join(s->cpu, NULL);
		s->started = 0;
	}
	if (s->have_res)
		bad |= STEP(cuMemFree(s->res));
	if (s->have_host)
		bad |= STEP(cuMemFreeHost(s->host));
	if (s->have_module)
		bad |= STEP(cuModuleUnload(s->module));
	if (s->have_ctx)
		bad |= STEP(cuCtxDestroy(s->ctx));
	return (bad);
}

/* The way out, and the proof that it was the only one: no worker thread is left. */
static int
finish(struct session *s)
{
	int bad = teardown(s);

	if (atomic_load(&workers_live) != 0) {
		printf("a worker thread outlives the exercise\n");
		bad = 1;
	}
	return (bad);
}

/* The counter exercise, up to the check of the count: 0 ran, 1 failed; the caller tears down. */
static int
run_atomic(struct session *s, int *got_out)
{
	CUfunction fn;
	uint32_t n = GPU_ADDS;
	void *params[] = { &s->dev, &n };

	if (setup(s) || STEP(cuModuleGetFunction(&fn, s->module, "count")))
		return (1);
	s->run.counter = s->host;
	if (start_worker(s, cpu_adds))
		return (1);
	/* the launch of this library returns when the grid has ended */
	if (launch(fn, GPU_THREADS, params) || STEP(cuCtxSynchronize()))
		return (1);
	pthread_join(s->cpu, NULL);
	s->started = 0;
	*got_out = (int)atomic_load(s->run.counter);
	return (0);
}

static int
exercise_atomic(void)
{
	struct session s;
	uint32_t want = GPU_THREADS * GPU_ADDS + CPU_ADDS;
	int got = 0, bad;

	memset(&s, 0, sizeof(s));
	bad = run_atomic(&s, &got);
	if (!bad) {
		printf("sysatomic expected %u received %u (lost updates %d)\n", want, (uint32_t)got, (int)(want - (uint32_t)got));
		bad = (uint32_t)got != want;
	}
	return (finish(&s) || bad);
}

/* The flag exercise, up to the check of the counts: 0 ran, 1 failed; the caller tears down. */
static int
run_flag(struct session *s, uint32_t out[RESULT_WORDS])
{
	CUfunction fn;
	uint32_t rounds = ROUNDS, limit = GPU_SPIN_LIMIT;
	void *params[] = { &s->dev, &rounds, &s->res, &limit };

	if (setup(s) || STEP(cuModuleGetFunction(&fn, s->module, "exchange")) || STEP(cuMemAlloc(&s->res, RESULT_WORDS * sizeof(*out))))
		return (1);
	s->have_res = 1;
	out[0] = out[1] = 0;
	if (STEP(cuMemcpyHtoD(s->res, out, RESULT_WORDS * sizeof(*out))))
		return (1);
	s->run.area = s->host;
	s->run.cpu_stale = s->run.cpu_late = 0;
	if (start_worker(s, cpu_exchange))
		return (1);
	if (launch(fn, 1, params) || STEP(cuCtxSynchronize()))
		return (1);
	pthread_join(s->cpu, NULL);
	s->started = 0;
	return (STEP(cuMemcpyDtoH(out, s->res, RESULT_WORDS * sizeof(*out))));
}

static int
exercise_flag(void)
{
	struct session s;
	uint32_t out[RESULT_WORDS] = { 0, 0 };
	int bad;

	memset(&s, 0, sizeof(s));
	bad = run_flag(&s, out);
	if (!bad) {
		printf("sysflag rounds %d: the GPU saw %u old values and %u missing flags, "
		    "the CPU saw %d old values and %d missing flags\n", ROUNDS, out[0], out[1],
		    s.run.cpu_stale, s.run.cpu_late);
		bad = out[0] != 0 || out[1] != 0 || s.run.cpu_stale != 0 || s.run.cpu_late != 0;
	}
	return (finish(&s) || bad);
}

/* The PTX of the module the two exercises load: 0 printed, -1 unknown. */
int
coherence_dump(const char *name)
{
	if (strcmp(name, "sysatomic") != 0 && strcmp(name, "sysflag") != 0)
		return (-1);
	fputs(ptx_text, stdout);
	return (0);
}

void
coherence_names(FILE *out)
{
	fprintf(out, "sysatomic\nsysflag\n");
}

int
coherence_exercise(const char *name)
{
	if (strcmp(name, "sysatomic") == 0)
		return (exercise_atomic());
	if (strcmp(name, "sysflag") == 0)
		return (exercise_flag());
	return (-1);
}
