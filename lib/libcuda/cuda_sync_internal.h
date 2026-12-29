/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_sync_internal.h - the streams and the events: what the shared code
 * keeps (the handles and their rules) and what a provider offers (the
 * ordering and the clock behind them).
 */
#ifndef CUDA_NATIVE_CUDA_SYNC_INTERNAL_H_
#define CUDA_NATIVE_CUDA_SYNC_INTERNAL_H_

#include <stdint.h>

#include "cuda_internal.h"

/* The flags the library implements. */
#define CUDA_STREAM_FLAGS_KNOWN		((unsigned)CU_STREAM_NON_BLOCKING)
#define CUDA_EVENT_FLAGS_KNOWN		\
	((unsigned)(CU_EVENT_BLOCKING_SYNC | CU_EVENT_DISABLE_TIMING))

/* The nanoseconds in a millisecond, for the time between two events, and in
 * a second, for the clock. */
#define CUDA_NS_PER_MS			1000000.0
#define CUDA_NS_PER_SECOND		1000000000ULL

/*
 * What a provider offers to order work and to time it.  The shared code
 * owns the CUDA contract (the handles, the context of each, the flags, the
 * refusals); the provider owns what it takes for work to be done: the fake
 * provider models a timeline a test can hold back, the nvrm provider waits
 * on its compute queue and signals a slot of a semaphore pool.
 *
 * A null stream is the default stream of the context.  The shared code has
 * checked every handle before it calls: a provider never meets a stream or
 * an event of another context, nor one that is destroyed.
 */
struct cuda_sync_ops {
	/* Inclusive priority bounds. Lower numbers mean higher priority. */
	int least_priority;
	int greatest_priority;
	CUresult (*stream_create)(void *context, int priority, void **stream);
	CUresult (*stream_destroy)(void *stream);
	/* Return when the work queued on the stream is done. */
	CUresult (*stream_synchronize)(void *context, void *stream);
	/* CUDA_SUCCESS when the work is done, CUDA_ERROR_NOT_READY when not. */
	CUresult (*stream_query)(void *context, void *stream);
	/* The later work of the stream waits for the event. */
	CUresult (*stream_wait_event)(void *context, void *stream,
	    void *event);
	CUresult (*event_create)(void *context, void **event);
	CUresult (*event_destroy)(void *event);
	/* The event is reached when the work queued so far on the stream is
	 * done. */
	CUresult (*event_record)(void *context, void *event, void *stream);
	CUresult (*event_synchronize)(void *event);
	/* CUDA_SUCCESS when the event is reached, CUDA_ERROR_NOT_READY when
	 * not. */
	CUresult (*event_query)(void *event);
	/* The time the event was reached, in nanoseconds of the one clock
	 * of the provider; asked only of an event that is reached. */
	CUresult (*event_time)(void *event, uint64_t *nanoseconds);
};

/* What a stream and an event of a context have in common.  The registry
 * (cuda_sync.c) holds each kind in a list under one lock: a handle names a
 * stream or an event only while it is in its list, so a destroyed handle and
 * a handle that never was are refused alike. */
struct cuda_sync_handle {
	struct CUctx_st *context;
	unsigned flags;
	void *provider;		/* what the provider holds for the handle */
	unsigned busy;		/* calls using the handle now */
	struct cuda_sync_handle *next;
};

struct CUstream_st {
	struct cuda_sync_handle base;	/* first: the handle is the pointer */
	int priority;
	unsigned long long id; /* Assigned by the first ID query. */
};

struct CUevent_st {
	struct cuda_sync_handle base;	/* first: the handle is the pointer */
	int recorded;		/* cuEventRecord was called at least once */
};

/* The calling thread's context and the sync backend of its provider, or
 * the result that says why there is none. */
CUresult cuda_sync_enter(struct CUctx_st **context, const cuda_sync_ops **ops);
/* The stream a call names, in the context: null names the default stream
 * (and *entry is null); the stream stays alive until
 * cuda_stream_release().  The result says why there is none. */
CUresult cuda_stream_acquire(CUstream stream, struct CUctx_st *context,
    struct CUstream_st **entry);
void cuda_stream_release(struct CUstream_st *entry);
/* A null context observes an event in its own context. */
CUresult cuda_event_acquire(CUevent event, struct CUctx_st *context,
    struct CUevent_st **entry);
void cuda_event_release(struct CUevent_st *entry);
/* Put a new stream or event in its list. */
void cuda_stream_add(struct CUstream_st *entry);
void cuda_event_add(struct CUevent_st *entry);
/* Take a stream or an event out of its list, after the calls that use it
 * are done; the caller owns it afterwards.  The result says why there is
 * none. */
CUresult cuda_stream_take(CUstream stream, struct CUctx_st *context,
    struct CUstream_st **entry);
CUresult cuda_event_take(CUevent event, struct CUctx_st *context,
    struct CUevent_st **entry);
/* Release a taken handle after its provider destructor has finished. */
void cuda_sync_retire(struct cuda_sync_handle *entry);
/* A launch on a stream: the stream is checked against the context and the
 * work queued on it is waited for first (the work of this library runs when
 * it is submitted, so an earlier wait or record on the stream has to be
 * reached before the work runs).  The stream stays alive until
 * cuda_stream_release(). */
CUresult cuda_stream_run_begin(CUstream stream, struct CUctx_st *context,
    struct CUstream_st **held);

/* The one clock of the events of every provider: the monotonic clock, in
 * nanoseconds. */
uint64_t cuda_sync_now_ns(void);

/* The sync backends of the provider tables. */
extern const cuda_sync_ops cuda_fake_sync_ops;
extern const cuda_sync_ops cuda_nvrm_sync_ops;

#ifdef CUDA_NATIVE_TESTING
/* The fake timeline.  While it is held, an event that is recorded is not
 * reached; the release reaches every held event whose stream and whose
 * waits allow it.  A test holds the timeline to see NOT_READY and to block a
 * waiter. */
void cuda_fake_sync_hold(int on);
void cuda_fake_sync_release(void);
/* The clock of the fake timeline: the monotonic clock, or a clock the test
 * sets, in nanoseconds. */
void cuda_fake_sync_clock_manual(int on, uint64_t nanoseconds);
/* The fake streams and events alive now, for the leak checks. */
unsigned cuda_fake_sync_live(void);
#endif

#endif
