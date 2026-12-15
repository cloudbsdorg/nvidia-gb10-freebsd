/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * stream_waiter.h - a thread that runs one call of the driver API in a given
 * context and says when it is through, for the tests that must show a call
 * blocks until the timeline of the fake backend is released.
 */
#ifndef LIBCUDA_TEST_STREAM_WAITER_H_
#define LIBCUDA_TEST_STREAM_WAITER_H_

#include <pthread.h>
#include <time.h>

#include <cuda.h>
#include "t.h"

/* The time a test gives a waiter to show it is not blocked, in
 * nanoseconds. */
#define SETTLE_NS 50000000L

static inline void
settle(void)
{
	struct timespec wait = { 0, SETTLE_NS };

	(void)nanosleep(&wait, NULL);
}

/* A thread that runs one call in the context of the test and says when it is
 * through. */
struct waiter {
	int (*call)(struct waiter *);
	CUcontext context;
	CUfunction function;
	CUstream stream;
	CUevent event;
	int result;
	int through;
	pthread_t thread;
};

static inline void *
waiter_main(void *argument)
{
	struct waiter *w = argument;

	(void)cuCtxSetCurrent(w->context);
	w->result = w->call(w);
	__atomic_store_n(&w->through, 1, __ATOMIC_RELEASE);
	return (NULL);
}

static inline int
waiter_through(struct waiter *w)
{
	return (__atomic_load_n(&w->through, __ATOMIC_ACQUIRE));
}

static inline void
waiter_start(struct waiter *w, int (*call)(struct waiter *))
{
	w->call = call;
	w->through = 0;
	CHECK_EQ(pthread_create(&w->thread, NULL, waiter_main, w), 0);
}

static inline void
waiter_join(struct waiter *w)
{
	CHECK_EQ(pthread_join(w->thread, NULL), 0);
}

static inline int
call_event_sync(struct waiter *w)
{
	return ((int)cuEventSynchronize(w->event));
}

static inline int
call_stream_sync(struct waiter *w)
{
	return ((int)cuStreamSynchronize(w->stream));
}

static inline int
call_ctx_sync(struct waiter *w)
{
	(void)w;
	return ((int)cuCtxSynchronize());
}

static inline int
call_launch(struct waiter *w)
{
	return ((int)cuLaunchKernel(w->function, 1, 1, 1, 1, 1, 1, 0, w->stream,
	    NULL, NULL));
}


#endif
