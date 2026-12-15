/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * stream_order_test.c - what the streams and the events of libcuda do over
 * time, on the timeline of the fake backend: the time between two events,
 * the order of the work of two streams, a launch on a stream, the contexts
 * the handles belong to, the teardown, and the calls of several threads.
 *
 * The timeline is held and released by the test, and its clock is set by the
 * test, so nothing here depends on how fast the machine is: a wait that must
 * block is checked with a flag the waiter sets once it is through, and the
 * flag is read before the release and after it.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "stream_waiter.h"
#include "t.h"

/* The clock of the timeline, in nanoseconds, and the time the clock moves
 * between two records. */
#define CLOCK_START_NS 1000000000ULL
#define STEP_NS 3500000ULL
/* The threads of the concurrency check and the rounds each makes. */
#define WORKERS 4
#define ROUNDS 200
/* The streams and events the leak check creates. */
#define LEAK_COUNT 1000

static const char noargs_ptx[] =
    ".version 8.0\n.target sm_120\n.address_size 64\n"
    ".visible .entry noargs()\n{\n\tret;\n}\n";

static CUcontext ctx, ctx2;
static CUfunction function;

/* The time between two events is the time between the points they were
 * reached, in milliseconds; either order is a time. */
static void
check_elapsed(void)
{
	CUevent a = NULL, b = NULL, no_timing = NULL;
	CUstream s = NULL;
	float ms = 0;

	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&a, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&b, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&no_timing, CU_EVENT_DISABLE_TIMING),
	    CUDA_SUCCESS);
	cuda_fake_sync_clock_manual(1, CLOCK_START_NS);
	CHECK_EQ(cuEventRecord(a, s), CUDA_SUCCESS);
	cuda_fake_sync_clock_manual(1, CLOCK_START_NS + STEP_NS);
	CHECK_EQ(cuEventRecord(b, s), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecord(no_timing, s), CUDA_SUCCESS);
	CHECK_EQ(cuEventElapsedTime(&ms, a, b), CUDA_SUCCESS);
	CHECK(ms > 3.49f && ms < 3.51f);
	CHECK_EQ(cuEventElapsedTime(&ms, b, a), CUDA_SUCCESS);
	CHECK(ms < -3.49f && ms > -3.51f);
	CHECK_EQ(cuEventElapsedTime(&ms, a, a), CUDA_SUCCESS);
	CHECK(ms == 0.0f);
	/* An event made without timing has none, whichever side it is on. */
	CHECK_EQ(cuEventElapsedTime(&ms, a, no_timing),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventElapsedTime(&ms, no_timing, a),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK(strstr(cudaNativeFailureReason(), "DISABLE_TIMING") != NULL);
	/* A second record moves the event to the new point. */
	cuda_fake_sync_clock_manual(1, CLOCK_START_NS + 2 * STEP_NS);
	CHECK_EQ(cuEventRecord(a, s), CUDA_SUCCESS);
	CHECK_EQ(cuEventElapsedTime(&ms, a, b), CUDA_SUCCESS);
	CHECK(ms < -3.49f && ms > -3.51f);
	cuda_fake_sync_clock_manual(0, 0);
	CHECK_EQ(cuEventDestroy(a), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(b), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(no_timing), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
}

/* An event that is not reached: it is not ready, it has no time, a wait for
 * it blocks, and the release reaches it. */
static void
check_not_ready(void)
{
	CUevent e = NULL, f = NULL;
	CUstream s = NULL;
	struct waiter ev = { .context = ctx }, st = { .context = ctx };
	float ms = 0;

	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&f, 0), CUDA_SUCCESS);
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(e, s), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(e), CUDA_ERROR_NOT_READY);
	CHECK_EQ(cuStreamQuery(s), CUDA_ERROR_NOT_READY);
	CHECK_EQ(cuStreamQuery(NULL), CUDA_ERROR_NOT_READY);
	CHECK_EQ(cuEventRecord(f, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuEventElapsedTime(&ms, e, f), CUDA_ERROR_NOT_READY);
	CHECK(strstr(cudaNativeFailureReason(), "cuEventSynchronize") != NULL);
	CHECK_EQ(cuEventElapsedTime(&ms, f, e), CUDA_ERROR_NOT_READY);
	ev.event = e;
	st.stream = s;
	waiter_start(&ev, call_event_sync);
	waiter_start(&st, call_stream_sync);
	settle();
	CHECK_EQ(waiter_through(&ev), 0);
	CHECK_EQ(waiter_through(&st), 0);
	cuda_fake_sync_release();
	waiter_join(&ev);
	waiter_join(&st);
	CHECK_EQ(ev.result, CUDA_SUCCESS);
	CHECK_EQ(st.result, CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(e), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(f), CUDA_SUCCESS);
	CHECK_EQ(cuStreamQuery(s), CUDA_SUCCESS);
	CHECK_EQ(cuEventElapsedTime(&ms, e, f), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(f), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
}

/* The work of one stream is in order; the work of two streams is not,
 * unless an event ties them; the default stream is after both. */
static void
check_order(void)
{
	CUevent first = NULL, second = NULL, other = NULL, defaulted = NULL;
	CUstream a = NULL, b = NULL, c = NULL;

	CHECK_EQ(cuStreamCreate(&a, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&b, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&c, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&first, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&second, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&other, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&defaulted, 0), CUDA_SUCCESS);
	/* The first event of a is held; the second, recorded after the
	 * timeline is let go, is behind it in the same stream. */
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(first, a), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cuEventRecord(second, a), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(second), CUDA_ERROR_NOT_READY);
	/* Another stream has no order with a: its event is reached at once. */
	CHECK_EQ(cuEventRecord(other, c), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(other), CUDA_SUCCESS);
	/* b waits for the first event of a: what b records after it is behind
	 * it. */
	CHECK_EQ(cuStreamWaitEvent(b, first, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamQuery(b), CUDA_ERROR_NOT_READY);
	CHECK_EQ(cuEventRecord(other, b), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(other), CUDA_ERROR_NOT_READY);
	/* The default stream is after every stream of the context. */
	CHECK_EQ(cuEventRecord(defaulted, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(defaulted), CUDA_ERROR_NOT_READY);
	CHECK_EQ(cuStreamQuery(c), CUDA_SUCCESS);
	cuda_fake_sync_release();
	CHECK_EQ(cuEventQuery(first), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(second), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(other), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(defaulted), CUDA_SUCCESS);
	CHECK_EQ(cuStreamQuery(b), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(first), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(second), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(defaulted), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(a), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(b), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(c), CUDA_SUCCESS);
}

/* An event destroyed while a stream waits for it, and a stream destroyed
 * while an event is recorded on it, leave the others as they were. */
static void
check_destroy_while_pending(void)
{
	CUevent e = NULL, f = NULL;
	CUstream a = NULL, b = NULL;

	CHECK_EQ(cuStreamCreate(&a, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&b, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&f, 0), CUDA_SUCCESS);
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(e, a), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cuStreamWaitEvent(b, e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecord(f, b), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(a), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(f), CUDA_ERROR_NOT_READY);
	cuda_fake_sync_release();
	CHECK_EQ(cuEventQuery(f), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(f), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(b), CUDA_SUCCESS);
}

/* A wait is for the record the event had when the wait was made: a record
 * that comes after it is not waited for, and nothing deadlocks. */
static void
check_rerecord(void)
{
	CUstream s = NULL;
	CUevent e = NULL;

	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(e, s), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cuStreamWaitEvent(s, e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecord(e, s), CUDA_SUCCESS);
	cuda_fake_sync_release();
	CHECK_EQ(cuStreamQuery(s), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(e), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
}

/* A launch runs on its stream: it waits for what is queued before it, and a
 * stream that was destroyed or never made refuses it without running anything. */
static void
check_launch(void)
{
	CUmodule module = NULL;
	CUstream s = NULL, dead = NULL;
	CUevent e = NULL;
	struct waiter w = { .context = ctx };
	unsigned before;

	CHECK_EQ(cuModuleLoadData(&module, noargs_ptx), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetFunction(&function, module, "noargs"),
	    CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&dead, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(dead), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	before = cuda_fake_launch_count();
	CHECK_EQ(cuLaunchKernel(function, 1, 1, 1, 1, 1, 1, 0, s, NULL, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	CHECK_EQ(cuLaunchKernel(function, 1, 1, 1, 1, 1, 1, 0, dead, NULL, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuLaunchKernel(function, 1, 1, 1, 1, 1, 1, 0,
	    (CUstream)(void *)&before, NULL, NULL), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	/* The launch waits for the event its stream waits for. */
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(e, NULL), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cuStreamWaitEvent(s, e, 0), CUDA_SUCCESS);
	w.function = function;
	w.stream = s;
	waiter_start(&w, call_launch);
	settle();
	CHECK_EQ(waiter_through(&w), 0);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	cuda_fake_sync_release();
	waiter_join(&w);
	CHECK_EQ(w.result, CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 2);
	/* A launch on the default stream waits for every stream of the
	 * context. */
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(e, s), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	w.stream = NULL;
	waiter_start(&w, call_launch);
	settle();
	CHECK_EQ(waiter_through(&w), 0);
	CHECK_EQ(cuda_fake_launch_count(), before + 2);
	cuda_fake_sync_release();
	waiter_join(&w);
	CHECK_EQ(w.result, CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 3);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
}

/* The context synchronizes with every stream of it. */
static void
check_context_sync(void)
{
	CUevent e = NULL;
	CUstream s = NULL;
	struct waiter w = { .context = ctx };

	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSynchronize(), CUDA_SUCCESS);
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(e, s), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	waiter_start(&w, call_ctx_sync);
	settle();
	CHECK_EQ(waiter_through(&w), 0);
	cuda_fake_sync_release();
	waiter_join(&w);
	CHECK_EQ(w.result, CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
}

/* A handle belongs to the context that made it: another context refuses it,
 * and the context that made it still has it. */
static void
check_cross_context(void)
{
	CUstream s = NULL, s2 = NULL;
	CUevent e = NULL, e2 = NULL;
	float ms = 0;

	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecord(e, s), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s2, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e2, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(s), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuStreamQuery(s), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuStreamDestroy(s), CUDA_ERROR_INVALID_CONTEXT);
	CHECK(strstr(cudaNativeFailureReason(), "another context") != NULL);
	CHECK_EQ(cuStreamWaitEvent(s2, e, 0), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuStreamWaitEvent(s, e2, 0), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuEventRecord(e, s2), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuEventRecord(e2, s), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuEventSynchronize(e), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuEventQuery(e), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuEventDestroy(e), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuEventElapsedTime(&ms, e, e2), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuEventElapsedTime(&ms, e2, e), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuLaunchKernel(function, 1, 1, 1, 1, 1, 1, 0, s, NULL, NULL),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuEventDestroy(e2), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s2), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(s), CUDA_SUCCESS);
	CHECK_EQ(cuEventQuery(e), CUDA_SUCCESS);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
}

/* The streams and the events of a context go with it, and the handles are
 * not live handles afterwards. */
static void
check_context_teardown(void)
{
	CUcontext third = NULL;
	CUstream s = NULL;
	CUevent e = NULL;
	unsigned live = cuda_fake_sync_live();

	CHECK_EQ(cuCtxCreate(&third, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(third), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventRecord(e, s), CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_sync_live(), live + 2);
	CHECK_EQ(cuCtxDestroy(third), CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_sync_live(), live);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(s), CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuEventQuery(e), CUDA_ERROR_INVALID_HANDLE);
}

/* Many streams and events, made and destroyed: nothing is left. */
static void
check_leaks(void)
{
	CUstream s[8];
	CUevent e[8];
	unsigned live = cuda_fake_sync_live();
	unsigned i, j;

	for (i = 0; i < LEAK_COUNT / 8; i++) {
		for (j = 0; j < 8; j++) {
			CHECK_EQ(cuStreamCreate(&s[j], 0), CUDA_SUCCESS);
			CHECK_EQ(cuEventCreate(&e[j], 0), CUDA_SUCCESS);
			CHECK_EQ(cuEventRecord(e[j], s[j]), CUDA_SUCCESS);
		}
		for (j = 0; j < 8; j++) {
			CHECK_EQ(cuEventDestroy(e[j]), CUDA_SUCCESS);
			CHECK_EQ(cuStreamDestroy(s[j]), CUDA_SUCCESS);
		}
	}
	CHECK_EQ(cuda_fake_sync_live(), live);
}

static void *
worker_main(void *argument)
{
	CUstream s;
	CUevent a, b;
	float ms;
	int round;
	int *failed = argument;

	(void)cuCtxSetCurrent(ctx);
	for (round = 0; round < ROUNDS; round++) {
		if (cuStreamCreate(&s, 0) != CUDA_SUCCESS ||
		    cuEventCreate(&a, 0) != CUDA_SUCCESS ||
		    cuEventCreate(&b, 0) != CUDA_SUCCESS ||
		    cuEventRecord(a, s) != CUDA_SUCCESS ||
		    cuEventRecord(b, s) != CUDA_SUCCESS ||
		    cuEventSynchronize(b) != CUDA_SUCCESS ||
		    cuEventElapsedTime(&ms, a, b) != CUDA_SUCCESS ||
		    cuStreamSynchronize(s) != CUDA_SUCCESS ||
		    cuEventDestroy(a) != CUDA_SUCCESS ||
		    cuEventDestroy(b) != CUDA_SUCCESS ||
		    cuStreamDestroy(s) != CUDA_SUCCESS)
			*failed = 1;
	}
	return (NULL);
}

/* Several threads make, use and destroy their own streams and events at
 * once. */
static void
check_threads(void)
{
	pthread_t threads[WORKERS];
	int failed[WORKERS] = { 0 };
	unsigned live = cuda_fake_sync_live();
	int i;

	for (i = 0; i < WORKERS; i++)
		CHECK_EQ(pthread_create(&threads[i], NULL, worker_main,
		    &failed[i]), 0);
	for (i = 0; i < WORKERS; i++) {
		CHECK_EQ(pthread_join(threads[i], NULL), 0);
		CHECK_EQ(failed[i], 0);
	}
	CHECK_EQ(cuda_fake_sync_live(), live);
}

int
main(void)
{
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx2, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	check_elapsed();
	check_not_ready();
	check_order();
	check_destroy_while_pending();
	check_rerecord();
	check_launch();
	check_context_sync();
	check_cross_context();
	check_context_teardown();
	check_leaks();
	check_threads();
	CHECK_EQ(cuCtxDestroy(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("stream_order_test"));
}
