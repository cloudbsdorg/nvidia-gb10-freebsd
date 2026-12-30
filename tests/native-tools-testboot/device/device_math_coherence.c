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
 *              no update may be lost.  The two sides are made to overlap: the
 *              CPU adds nothing until every GPU thread has arrived at its loop
 *              (a start barrier), each side adds half of its updates and waits
 *              for the other side to have done the same (a rendezvous, after
 *              which both run their second halves together), and the GPU stays
 *              until the CPU is done.  Without these a fast host could finish
 *              its 256000 adds before the first GPU block ran, and the count
 *              would be right with no system-scope atomic ever in contention.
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

#include "coherence_layout.h"
#include "device_math.h"

enum {
	GPU_THREADS = 256,		/* one block of the counter kernel */
	GPU_ADDS = 1000,		/* adds of every GPU thread */
	CPU_ADDS = 256000,		/* adds of the CPU thread */
	ROUNDS = 20000,			/* rounds of the flag exchange */
	GPU_SPIN_LIMIT = 1 << 26,	/* polls of the GPU before it gives up */
	CPU_WAIT_SECONDS = 20,		/* the CPU waits this long for the GPU */
	LINE = 128,			/* a cache line of its own for each word */
	AREA_BYTES = 12 * LINE,
	RESULT_WORDS = 2,
	PTX_BYTES = 4096
};

/*
 * The control words of sysatomic, a line each after the four of the exchange: the GPU threads that have arrived at their loop, the
 * midpoint of the CPU, the GPU threads that have reached their midpoint, the end of the CPU, and the GPU waits that gave up.
 */
#define CTL_BYTES COHERENCE_CTL_BYTES
#define CTL_ARRIVED_BYTES COHERENCE_OFF_ARRIVED
#define CTL_CPU_HALF_BYTES COHERENCE_OFF_CPU_HALF
#define CTL_GPU_HALF_BYTES COHERENCE_OFF_GPU_HALF
#define CTL_CPU_DONE_BYTES COHERENCE_OFF_CPU_DONE
#define CTL_LATE_BYTES COHERENCE_OFF_LATE
#define CTL_CPU_SAMPLED_BYTES COHERENCE_OFF_CPU_SAMPLED
#define CTL_GPU_SAMPLED_BYTES COHERENCE_OFF_GPU_SAMPLED
#define CTL_GPU_BAD_BYTES COHERENCE_OFF_GPU_BAD
_Static_assert(CTL_BYTES == 4 * LINE && CTL_CPU_HALF_BYTES == LINE && CTL_GPU_HALF_BYTES == 2 * LINE && CTL_CPU_DONE_BYTES == 3 * LINE &&
    CTL_LATE_BYTES == 4 * LINE && CTL_CPU_SAMPLED_BYTES == 5 * LINE && CTL_GPU_SAMPLED_BYTES == 6 * LINE && CTL_GPU_BAD_BYTES == 7 * LINE, "the control words are a line each, as coherence_layout.h says");
#define CTL_ARRIVED (CTL_BYTES / sizeof(uint32_t))
#define CTL_CPU_HALF ((CTL_BYTES + CTL_CPU_HALF_BYTES) / sizeof(uint32_t))
#define CTL_GPU_HALF ((CTL_BYTES + CTL_GPU_HALF_BYTES) / sizeof(uint32_t))
#define CTL_CPU_DONE ((CTL_BYTES + CTL_CPU_DONE_BYTES) / sizeof(uint32_t))
#define CTL_LATE ((CTL_BYTES + CTL_LATE_BYTES) / sizeof(uint32_t))
#define CTL_CPU_SAMPLED ((CTL_BYTES + CTL_CPU_SAMPLED_BYTES) / sizeof(uint32_t))
#define CTL_GPU_SAMPLED ((CTL_BYTES + CTL_GPU_SAMPLED_BYTES) / sizeof(uint32_t))
#define CTL_GPU_BAD ((CTL_BYTES + CTL_GPU_BAD_BYTES) / sizeof(uint32_t))

/* The words of the exchange area: data and flag of each direction, a line each. */
#define DATA_TO_GPU (COHERENCE_OFF_DATA_TO_GPU / sizeof(uint32_t))
#define FLAG_TO_GPU (COHERENCE_OFF_FLAG_TO_GPU / sizeof(uint32_t))
#define DATA_TO_CPU (COHERENCE_OFF_DATA_TO_CPU / sizeof(uint32_t))
#define FLAG_TO_CPU (COHERENCE_OFF_FLAG_TO_CPU / sizeof(uint32_t))

_Static_assert(COHERENCE_RESULT_STALE_BYTES == 0 && COHERENCE_RESULT_LATE_BYTES == sizeof(uint32_t), "out[] of sysflag is the two words of the layout");

/* a number of the layout as text, for the kernels */
#define TEXT_(x) #x
#define TEXT(x) TEXT_(x)

static const char ptx_text[] =
    ".version 8.8\n.target sm_120\n.address_size 64\n"
    /* count: every thread adds one, n times, at the scope of the system.  It arrives, adds half, and meets the CPU at the midpoint:
     * both sides announce their midpoints (a release) and read the other's (an acquire); once both are in, each side samples the counter
     * (the GPU threads and the CPU thread each; nothing adds in that window), announces that it has sampled and waits for the other
     * side's announcement; only then the second halves run.  It stays until the CPU is done.  ctl is the control words, a line each
     * (coherence_layout.h); mid is the counter the samples must see, threads the number of threads of the block. */
    ".visible .entry count(.param .u64 ctr, .param .u32 n, .param .u64 ctl, .param .u32 limit, .param .u32 mid, .param .u32 thr) {\n"
    ".reg .b64 %c; .reg .b64 %k; .reg .b32 %n; .reg .b32 %h; .reg .b32 %i; .reg .b32 %old; .reg .b32 %f; .reg .b32 %g; .reg .b32 %v;\n"
    ".reg .b32 %lim; .reg .b32 %s; .reg .b32 %mid; .reg .b32 %thr; .reg .pred %p; .reg .pred %q;\n"
    "ld.param.u64 %c,[ctr]; ld.param.u32 %n,[n]; ld.param.u64 %k,[ctl]; ld.param.u32 %lim,[limit]; ld.param.u32 %mid,[mid];\n"
    "ld.param.u32 %thr,[thr];\n"
    "shr.u32 %h,%n,1; mov.u32 %i,0;\n"
    "atom.sys.global.add.u32 %old,[%k+" TEXT(COHERENCE_OFF_ARRIVED) "],1;\n"
    "first: setp.ge.u32 %p,%i,%h; @%p bra half; atom.sys.global.add.u32 %old,[%c],1; add.u32 %i,%i,1; bra first;\n"
    /* the midpoint of this side: atom.release.sys is a release at the scope of the system, so every first-half add of this thread
     * (each a relaxed atom.sys on the counter) is ordered before the announcement for every observer of system memory that reads the
     * announcement with acquire at that scope (the CPU's acquire load of the word, and the acquire loads of the other GPU threads).
     * Each thread's announcement is a release add on the same word, and the reader takes the last of them (the count of all threads),
     * which is in the release sequence of every one of them, so it synchronizes with all of them.  The same fence and scope are used
     * for the announcement of the sample below. */
    "half: atom.release.sys.global.add.u32 %old,[%k+" TEXT(COHERENCE_OFF_GPU_HALF) "],1; mov.u32 %s,0;\n"
    /* in when the CPU's announcement (a release store, read here with ld.acquire.sys) and all the threads' announcements are seen */
    "meet: ld.acquire.sys.global.u32 %f,[%k+" TEXT(COHERENCE_OFF_CPU_HALF) "]; ld.acquire.sys.global.u32 %g,[%k+"
    TEXT(COHERENCE_OFF_GPU_HALF) "]; setp.eq.u32 %p,%f,1; setp.eq.u32 %q,%g,%thr; and.pred %p,%p,%q; @%p bra sample;\n"
    "add.u32 %s,%s,1; setp.lt.u32 %p,%s,%lim; @%p bra meet; atom.sys.global.add.u32 %old,[%k+" TEXT(COHERENCE_OFF_LATE) "],1; bra second;\n"
    /* the sample, while both sides are held: it is the first halves of both sides, no more (the second halves have not started: they
     * wait for the CPU's announcement below) and no less (the announcements above ordered every first-half add before it) */
    "sample: ld.acquire.sys.global.u32 %v,[%c]; setp.ne.u32 %p,%v,%mid; @%p atom.sys.global.add.u32 %old,[%k+"
    TEXT(COHERENCE_OFF_GPU_BAD) "],1;\n"
    "atom.release.sys.global.add.u32 %old,[%k+" TEXT(COHERENCE_OFF_GPU_SAMPLED) "],1; mov.u32 %s,0;\n"
    "sampled: ld.acquire.sys.global.u32 %f,[%k+" TEXT(COHERENCE_OFF_CPU_SAMPLED) "]; setp.eq.u32 %p,%f,1; @%p bra second;\n"
    "add.u32 %s,%s,1; setp.lt.u32 %p,%s,%lim; @%p bra sampled; atom.sys.global.add.u32 %old,[%k+" TEXT(COHERENCE_OFF_LATE) "],1;\n"
    "second: setp.ge.u32 %p,%i,%n; @%p bra stay; atom.sys.global.add.u32 %old,[%c],1; add.u32 %i,%i,1; bra second;\n"
    "stay: mov.u32 %s,0;\n"
    "until: ld.acquire.sys.global.u32 %f,[%k+" TEXT(COHERENCE_OFF_CPU_DONE) "]; setp.eq.u32 %p,%f,1; @%p bra done;\n"
    "add.u32 %s,%s,1; setp.lt.u32 %p,%s,%lim; @%p bra until; atom.sys.global.add.u32 %old,[%k+" TEXT(COHERENCE_OFF_LATE) "],1;\n"
    "done: ret; }\n"
    /* exchange: one thread; waits for the flag of round i with an acquire load */
    ".visible .entry exchange(.param .u64 area, .param .u32 rounds, .param .u64 res, .param .u32 limit) {\n"
    ".reg .b64 %a; .reg .b64 %r; .reg .b32 %rounds; .reg .b32 %limit; .reg .b32 %i; .reg .b32 %f; .reg .b32 %d;\n"
    ".reg .b32 %spin; .reg .b32 %stale; .reg .b32 %late; .reg .pred %p; .reg .pred %q;\n"
    "ld.param.u64 %a,[area]; ld.param.u32 %rounds,[rounds]; ld.param.u64 %r,[res]; ld.param.u32 %limit,[limit];\n"
    "mov.u32 %i,1; mov.u32 %stale,0; mov.u32 %late,0;\n"
    "round: setp.gt.u32 %p,%i,%rounds; @%p bra finish;\n"
    "mov.u32 %spin,0;\n"
    "wait: ld.acquire.sys.global.u32 %f,[%a+" TEXT(COHERENCE_OFF_FLAG_TO_GPU) "]; setp.eq.u32 %q,%f,%i; @%q bra got;\n"
    "add.u32 %spin,%spin,1; setp.lt.u32 %q,%spin,%limit; @%q bra wait;\n"
    "add.u32 %late,%late,1; bra finish;\n"
    "got: ld.global.u32 %d,[%a+" TEXT(COHERENCE_OFF_DATA_TO_GPU) "]; setp.ne.u32 %q,%d,%i; @%q add.u32 %stale,%stale,1;\n"
    "st.global.u32 [%a+" TEXT(COHERENCE_OFF_DATA_TO_CPU) "],%i; st.release.sys.global.u32 [%a+" TEXT(COHERENCE_OFF_FLAG_TO_CPU) "],%i;\n"
    "add.u32 %i,%i,1; bra round;\n"
    "finish: st.global.u32 [%r+" TEXT(COHERENCE_RESULT_STALE_BYTES) "],%stale; st.global.u32 [%r+" TEXT(COHERENCE_RESULT_LATE_BYTES) "],%late; ret; }\n";

struct shared_run {
	_Atomic uint32_t *area;		/* the words of the exchange area, host side */
	_Atomic uint32_t *counter;
	_Atomic int cancel;		/* the exercise is ending: the worker stops waiting and returns */
	int cpu_stale;
	int cpu_late;
	uint32_t midpoint;		/* the counter as the CPU sampled it while both sides were held at their midpoints */
	int sample_bad;			/* the sample was not the first halves of both sides */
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
	char target[DEVICE_TARGET_TEXT];	/* the text of the kernels with the target of the card */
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

/* The CPU adds of count n, to the counter. */
static void
add_to_counter(struct shared_run *run, int n)
{
	for (int i = 0; i < n; i++)
		atomic_fetch_add_explicit(run->counter, 1, memory_order_relaxed);
}

/*
 * The rendezvous of the CPU side at the midpoints: wait until every GPU thread has announced its midpoint (an acquire load of the count,
 * the last of the threads' release adds, so every first-half add of the GPU is visible here), take the sample of the counter while both
 * sides are held (the GPU threads wait for CPU_SAMPLED below and this thread has not started its second half), wait until every GPU
 * thread has taken its sample too, and only then announce the end of the sampling with a release.  1: the second half may start.
 */
static int
cpu_meets_gpu(struct shared_run *run)
{
	if (!wait_for(run, &run->area[CTL_GPU_HALF], GPU_THREADS))
		return (0);
	run->midpoint = atomic_load_explicit(run->counter, memory_order_acquire);
	run->sample_bad = run->midpoint != GPU_THREADS * (GPU_ADDS / 2) + CPU_ADDS / 2;
	if (!wait_for(run, &run->area[CTL_GPU_SAMPLED], GPU_THREADS))
		return (0);
	atomic_store_explicit(&run->area[CTL_CPU_SAMPLED], 1, memory_order_release);
	return (1);
}

/*
 * The CPU side of sysatomic: nothing is added before every GPU thread has arrived at its loop (the start barrier); the first half is
 * added; the midpoint is announced with a release and the GPU's is met (the rendezvous above, after which the second halves of both
 * sides run together); the second half is added.  The end is announced in every case, and so is the end of the sampling, so that the GPU
 * does not wait for a CPU that gave up.  A wait that gives up (the GPU never came, or the exercise is ending) counts as late and skips
 * what follows it.
 */
static void *
cpu_adds(void *arg)
{
	struct shared_run *run = arg;

	atomic_fetch_add(&workers_live, 1);
	if (!wait_for(run, &run->area[CTL_ARRIVED], GPU_THREADS)) {
		run->cpu_late++;
	} else {
		add_to_counter(run, CPU_ADDS / 2);
		atomic_store_explicit(&run->area[CTL_CPU_HALF], 1, memory_order_release);
		if (cpu_meets_gpu(run))
			add_to_counter(run, CPU_ADDS - CPU_ADDS / 2);
		else
			run->cpu_late++;
	}
	atomic_store_explicit(&run->area[CTL_CPU_SAMPLED], 1, memory_order_release);
	atomic_store_explicit(&run->area[CTL_CPU_DONE], 1, memory_order_release);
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
	const char *loaded = device_ptx_text(ptx_text, s->target, sizeof(s->target));

	if (loaded == NULL || STEP(cuModuleLoadData(&s->module, loaded)))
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
	uint32_t n = GPU_ADDS, limit = GPU_SPIN_LIMIT;
	CUdeviceptr ctl;
	uint32_t mid = GPU_THREADS * (GPU_ADDS / 2) + CPU_ADDS / 2, threads = GPU_THREADS;
	void *params[] = { &s->dev, &n, &ctl, &limit, &mid, &threads };

	if (setup(s) || STEP(cuModuleGetFunction(&fn, s->module, "count")))
		return (1);
	ctl = s->dev + CTL_BYTES;
	s->run.counter = s->host;
	s->run.area = s->host;
	s->run.cpu_late = 0;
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
		uint32_t gpu_late = atomic_load(&s.run.area[CTL_LATE]), gpu_bad = atomic_load(&s.run.area[CTL_GPU_BAD]);

		printf("sysatomic expected %u received %u (lost updates %d); the two sides met at their midpoints: "
		    "%u GPU waits and %d CPU waits gave up; the sample taken while both were held was %u for the CPU (the first halves are %u) "
		    "and wrong for %u GPU threads\n", want, (uint32_t)got, (int)(want - (uint32_t)got), gpu_late, s.run.cpu_late,
		    s.run.midpoint, (uint32_t)(GPU_THREADS * (GPU_ADDS / 2) + CPU_ADDS / 2), gpu_bad);
		bad = (uint32_t)got != want || gpu_late != 0 || s.run.cpu_late != 0 || s.run.sample_bad || gpu_bad != 0;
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
