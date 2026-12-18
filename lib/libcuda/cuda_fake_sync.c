/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The fake provider, the stream and event backend: a timeline of its own.
 * The fake device runs no work, so the only things that take time are the
 * events and the waits of the streams.  An event is reached when
 *
 *  - the events recorded before it on its stream are reached (the default
 *    stream also waits for the events of every stream of its context),
 *  - the event its stream was told to wait for is reached, and
 *  - the test does not hold the timeline.
 *
 * A test holds the timeline to see an event that is not reached, to block
 * a waiter and to order two streams by an event; it releases it to reach
 * the events in the order they were recorded.  The time of an event is the
 * clock when it was reached: the monotonic clock, or one the test sets.
 */
#include <pthread.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_fake_internal.h"
#include "cuda_sync_internal.h"

struct fake_stream {
	unsigned refs;
};

/* One event, or the marker a wait of a stream leaves in its order. */
struct fake_event {
	unsigned refs;
	int pending;		/* recorded and not reached */
	int gated;		/* held back by the test */
	int marker;		/* a wait of a stream, not an event */
	void *context;
	struct fake_stream *stream;	/* null: the default stream */
	struct fake_event *wait_on;	/* the event this one waits for */
	unsigned wait_generation;	/* the record of wait_on it waits for */
	unsigned generation;		/* the records of this event so far */
	uint64_t ns;
	struct fake_event *next;	/* the pending list, in order */
};

static pthread_mutex_t fake_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t fake_reached = PTHREAD_COND_INITIALIZER;
static struct fake_event *pending_head, *pending_tail;
static int fake_held;
static int clock_manual;
static uint64_t clock_ns;
static unsigned fake_alive;

static uint64_t
fake_now_locked(void)
{
	return (clock_manual ? clock_ns : cuda_sync_now_ns());
}

static void
event_unref_locked(struct fake_event *event)
{
	struct fake_event *wait_on;
	struct fake_stream *stream;

	while (event != NULL && --event->refs == 0) {
		wait_on = event->wait_on;
		stream = event->stream;
		if (stream != NULL && --stream->refs == 0) {
			free(stream);
			fake_alive--;
		}
		free(event);
		fake_alive--;
		event = wait_on;
	}
}

/* Whether an event that is pending can be reached now: nothing before it
 * in its stream is pending, nothing it waits for is pending and the test
 * does not hold it. */
static int
event_ready_locked(const struct fake_event *event)
{
	const struct fake_event *before;

	if (event->gated)
		return (0);
	/* A wait is for the record the event had when the wait was made: a
	 * record that came after it is not waited for. */
	if (event->wait_on != NULL && event->wait_on->pending &&
	    event->wait_on->generation == event->wait_generation)
		return (0);
	for (before = pending_head; before != event; before = before->next) {
		if (event->stream == NULL) {
			if (before->context == event->context)
				return (0);
		} else if (before->stream == event->stream) {
			return (0);
		}
	}
	return (1);
}

/* Reach every event that can be reached, until none can.  Time: O(P^2)
 * for P pending events, which a test keeps to a handful; Space: O(1). */
static void
settle_locked(void)
{
	struct fake_event *event, *next, *prev;
	int changed;

	do {
		changed = 0;
		prev = NULL;
		for (event = pending_head; event != NULL; event = next) {
			next = event->next;
			if (!event_ready_locked(event)) {
				prev = event;
				continue;
			}
			if (prev != NULL)
				prev->next = next;
			else
				pending_head = next;
			if (pending_tail == event)
				pending_tail = prev;
			event->pending = 0;
			event->ns = fake_now_locked();
			changed = 1;
			/* The list held a reference. */
			event_unref_locked(event);
		}
	} while (changed);
	pthread_cond_broadcast(&fake_reached);
}

static void
pending_append_locked(struct fake_event *event)
{
	event->pending = 1;
	event->gated = fake_held;
	event->refs++;
	event->next = NULL;
	if (pending_tail != NULL)
		pending_tail->next = event;
	else
		pending_head = event;
	pending_tail = event;
}

static CUresult
fake_stream_create(void *context, int priority, void **stream)
{
	struct fake_stream *created;

	(void)context;
	(void)priority;
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->refs = 1;
	pthread_mutex_lock(&fake_lock);
	fake_alive++;
	pthread_mutex_unlock(&fake_lock);
	*stream = created;
	return (CUDA_SUCCESS);
}

static CUresult
fake_stream_destroy(void *stream)
{
	struct fake_stream *owned = stream;

	pthread_mutex_lock(&fake_lock);
	if (--owned->refs == 0) {
		free(owned);
		fake_alive--;
	}
	pthread_mutex_unlock(&fake_lock);
	return (CUDA_SUCCESS);
}

/* Whether an event of the stream (of the context, for the default stream)
 * is pending. */
static int
stream_busy_locked(void *context, const struct fake_stream *stream)
{
	const struct fake_event *event;

	for (event = pending_head; event != NULL; event = event->next)
		if (stream == NULL ? event->context == context :
		    event->stream == stream)
			return (1);
	return (0);
}

static CUresult
fake_stream_synchronize(void *context, void *stream)
{
	pthread_mutex_lock(&fake_lock);
	while (stream_busy_locked(context, stream))
		pthread_cond_wait(&fake_reached, &fake_lock);
	pthread_mutex_unlock(&fake_lock);
	return (CUDA_SUCCESS);
}

static CUresult
fake_stream_query(void *context, void *stream)
{
	int busy;

	pthread_mutex_lock(&fake_lock);
	busy = stream_busy_locked(context, stream);
	pthread_mutex_unlock(&fake_lock);
	return (busy ? CUDA_ERROR_NOT_READY : CUDA_SUCCESS);
}

/* Make a record of an event on a stream: the stream and the wait the
 * event carries are kept by reference. */
static void
event_attach_locked(struct fake_event *event, void *context,
    struct fake_stream *stream, struct fake_event *wait_on)
{
	if (event->stream != NULL && --event->stream->refs == 0) {
		free(event->stream);
		fake_alive--;
	}
	event->context = context;
	event->stream = stream;
	if (stream != NULL)
		stream->refs++;
	/* A record that replaces an earlier one lets go of its wait. */
	event_unref_locked(event->wait_on);
	event->wait_on = wait_on;
	if (wait_on != NULL) {
		wait_on->refs++;
		event->wait_generation = wait_on->generation;
	}
}

static CUresult
fake_stream_wait_event(void *context, void *stream, void *event)
{
	struct fake_event *marker;

	marker = calloc(1, sizeof(*marker));
	if (marker == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	marker->refs = 1;
	marker->marker = 1;
	pthread_mutex_lock(&fake_lock);
	fake_alive++;
	event_attach_locked(marker, context, stream, event);
	pending_append_locked(marker);
	/* The owner's reference goes: the list keeps the marker. */
	marker->refs--;
	settle_locked();
	pthread_mutex_unlock(&fake_lock);
	return (CUDA_SUCCESS);
}

static CUresult
fake_event_create(void *context, void **event)
{
	struct fake_event *created;

	(void)context;
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->refs = 1;
	pthread_mutex_lock(&fake_lock);
	fake_alive++;
	pthread_mutex_unlock(&fake_lock);
	*event = created;
	return (CUDA_SUCCESS);
}

static CUresult
fake_event_destroy(void *event)
{
	pthread_mutex_lock(&fake_lock);
	/* An event that is still pending stays in the list until it is
	 * reached: its reference is the list's. */
	event_unref_locked(event);
	pthread_mutex_unlock(&fake_lock);
	return (CUDA_SUCCESS);
}

static CUresult
fake_event_record(void *context, void *event, void *stream)
{
	struct fake_event *recorded = event;

	pthread_mutex_lock(&fake_lock);
	/* A second record of an event that is pending moves it: the first
	 * record is gone. */
	if (recorded->pending) {
		struct fake_event *prev = NULL, *at;

		for (at = pending_head; at != recorded; at = at->next)
			prev = at;
		if (prev != NULL)
			prev->next = recorded->next;
		else
			pending_head = recorded->next;
		if (pending_tail == recorded)
			pending_tail = prev;
		recorded->pending = 0;
		event_unref_locked(recorded);
	}
	event_attach_locked(recorded, context, stream, NULL);
	recorded->generation++;
	pending_append_locked(recorded);
	settle_locked();
	pthread_mutex_unlock(&fake_lock);
	return (CUDA_SUCCESS);
}

static CUresult
fake_event_synchronize(void *event)
{
	struct fake_event *waited = event;

	pthread_mutex_lock(&fake_lock);
	while (waited->pending)
		pthread_cond_wait(&fake_reached, &fake_lock);
	pthread_mutex_unlock(&fake_lock);
	return (CUDA_SUCCESS);
}

static CUresult
fake_event_query(void *event)
{
	struct fake_event *asked = event;
	int pending;

	pthread_mutex_lock(&fake_lock);
	pending = asked->pending;
	pthread_mutex_unlock(&fake_lock);
	return (pending ? CUDA_ERROR_NOT_READY : CUDA_SUCCESS);
}

static CUresult
fake_event_time(void *event, uint64_t *nanoseconds)
{
	struct fake_event *asked = event;

	pthread_mutex_lock(&fake_lock);
	*nanoseconds = asked->ns;
	pthread_mutex_unlock(&fake_lock);
	return (CUDA_SUCCESS);
}

const cuda_sync_ops cuda_fake_sync_ops = {
	.least_priority = CU_STREAM_PRIORITY_LEAST,
	.greatest_priority = CU_STREAM_PRIORITY_GREATEST,
	.stream_create = fake_stream_create,
	.stream_destroy = fake_stream_destroy,
	.stream_synchronize = fake_stream_synchronize,
	.stream_query = fake_stream_query,
	.stream_wait_event = fake_stream_wait_event,
	.event_create = fake_event_create,
	.event_destroy = fake_event_destroy,
	.event_record = fake_event_record,
	.event_synchronize = fake_event_synchronize,
	.event_query = fake_event_query,
	.event_time = fake_event_time
};

#ifdef CUDA_NATIVE_TESTING
void
cuda_fake_sync_hold(int on)
{
	pthread_mutex_lock(&fake_lock);
	fake_held = on;
	pthread_mutex_unlock(&fake_lock);
}

void
cuda_fake_sync_release(void)
{
	struct fake_event *event;

	pthread_mutex_lock(&fake_lock);
	fake_held = 0;
	for (event = pending_head; event != NULL; event = event->next)
		event->gated = 0;
	settle_locked();
	pthread_mutex_unlock(&fake_lock);
}

void
cuda_fake_sync_clock_manual(int on, uint64_t nanoseconds)
{
	pthread_mutex_lock(&fake_lock);
	clock_manual = on;
	clock_ns = nanoseconds;
	pthread_mutex_unlock(&fake_lock);
}

unsigned
cuda_fake_sync_live(void)
{
	unsigned alive;

	pthread_mutex_lock(&fake_lock);
	alive = fake_alive;
	pthread_mutex_unlock(&fake_lock);
	return (alive);
}
#endif
