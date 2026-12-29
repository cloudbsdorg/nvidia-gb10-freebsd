/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The events of the driver API.  An event is a point in the work of a
 * stream: it is reached when the work queued before it is done.  An event
 * that was never recorded is reached at once, and the time between two
 * reached events is the time between the points.  The handles and their
 * checks are here; the clock and the ordering are the provider's
 * (cuda_sync_internal.h).
 */
#include <pthread.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_sync_internal.h"

CUresult
cuEventCreate(CUevent *phEvent, unsigned int flags)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUevent_st *entry;
	CUresult result;

	if (phEvent == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if ((flags & CU_EVENT_INTERPROCESS) != 0) {
		cuda_reason_set("an event shared between processes is not "
		    "implemented: drop CU_EVENT_INTERPROCESS");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	if ((flags & ~CUDA_EVENT_FLAGS_KNOWN) != 0) {
		cuda_reason_set("the event flags are not ones this library "
		    "knows: pass CU_EVENT_DEFAULT, CU_EVENT_BLOCKING_SYNC or "
		    "CU_EVENT_DISABLE_TIMING");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	entry = calloc(1, sizeof(*entry));
	if (entry == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	entry->base.context = context;
	entry->base.flags = flags;
	result = ops->event_create(context->provider_context, &entry->base.provider);
	if (result != CUDA_SUCCESS) {
		free(entry);
		return (result);
	}
	cuda_event_add(entry);
	*phEvent = entry;
	return (CUDA_SUCCESS);
}

CUresult
cuEventDestroy(CUevent hEvent)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUevent_st *entry;
	CUresult result;
	int cancel_state;

	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cancel_state);
	result = cuda_event_take(hEvent, context, &entry);
	if (result == CUDA_SUCCESS) {
		result = ops->event_destroy(entry->base.provider);
		cuda_sync_retire(&entry->base);
	}
	(void)pthread_setcancelstate(cancel_state, NULL);
	return (result);
}

CUresult
cuEventRecord(CUevent hEvent, CUstream hStream)
{
	return (cuEventRecordWithFlags(hEvent, hStream, CU_EVENT_RECORD_DEFAULT));
}

CUresult
cuEventRecordWithFlags(CUevent hEvent, CUstream hStream, unsigned int flags)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUstream_st *stream;
	struct CUevent_st *event;
	CUresult result;

	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	/* EXTERNAL changes graph construction only during capture. */
	if (flags != CU_EVENT_RECORD_DEFAULT && flags != CU_EVENT_RECORD_EXTERNAL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_event_acquire(hEvent, context, &event);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_stream_acquire(hStream, context, &stream);
	if (result != CUDA_SUCCESS) {
		cuda_event_release(event);
		return (result);
	}
	result = ops->event_record(context->provider_context, event->base.provider,
	    stream != NULL ? stream->base.provider : NULL);
	if (result == CUDA_SUCCESS)
		__atomic_store_n(&event->recorded, 1, __ATOMIC_RELEASE);
	cuda_stream_release(stream);
	cuda_event_release(event);
	return (result);
}

enum event_observation {
	EVENT_QUERY,
	EVENT_SYNCHRONIZE,
};

static CUresult
event_observe(CUevent handle, enum event_observation observation)
{
	const cuda_sync_ops *ops;
	struct CUevent_st *event;
	CUresult result;
	int cancel_state;

	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	if (cuda_current_context() == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cancel_state);
	result = cuda_event_acquire(handle, NULL, &event);
	if (result == CUDA_SUCCESS &&
	    __atomic_load_n(&event->recorded, __ATOMIC_ACQUIRE)) {
		ops = event->base.context->device->provider->sync;
		result = observation == EVENT_SYNCHRONIZE ?
		    ops->event_synchronize(event->base.provider) :
		    ops->event_query(event->base.provider);
	}
	cuda_event_release(event);
	(void)pthread_setcancelstate(cancel_state, NULL);
	return (result);
}

CUresult
cuEventSynchronize(CUevent hEvent)
{
	return (event_observe(hEvent, EVENT_SYNCHRONIZE));
}

CUresult
cuEventQuery(CUevent hEvent)
{
	return (event_observe(hEvent, EVENT_QUERY));
}

/* The two events of a time: both recorded, both made with timing, both
 * reached.  The refusals name the one that is wrong. */
static CUresult
elapsed_check(const struct CUevent_st *event, const cuda_sync_ops *ops)
{
	CUresult result;

	if ((event->base.flags & CU_EVENT_DISABLE_TIMING) != 0) {
		cuda_reason_set("an event made with CU_EVENT_DISABLE_TIMING "
		    "has no time: create it without that flag");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	if (!__atomic_load_n(&event->recorded, __ATOMIC_ACQUIRE)) {
		cuda_reason_set("an event that was never recorded has no "
		    "time: record it with cuEventRecord first");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	result = ops->event_query(event->base.provider);
	if (result == CUDA_ERROR_NOT_READY)
		cuda_reason_set("an event that is not reached yet has no time: "
		    "call cuEventSynchronize first");
	return (result);
}

CUresult
cuEventElapsedTime(float *pMilliseconds, CUevent hStart, CUevent hEnd)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUevent_st *start, *end;
	uint64_t start_ns = 0, end_ns = 0;
	CUresult result;

	if (pMilliseconds == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_event_acquire(hStart, context, &start);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_event_acquire(hEnd, context, &end);
	if (result != CUDA_SUCCESS) {
		cuda_event_release(start);
		return (result);
	}
	result = elapsed_check(start, ops);
	if (result == CUDA_SUCCESS)
		result = elapsed_check(end, ops);
	if (result == CUDA_SUCCESS)
		result = ops->event_time(start->base.provider, &start_ns);
	if (result == CUDA_SUCCESS)
		result = ops->event_time(end->base.provider, &end_ns);
	if (result == CUDA_SUCCESS)
		*pMilliseconds = (float)((double)((int64_t)(end_ns - start_ns)) /
		    CUDA_NS_PER_MS);
	cuda_event_release(end);
	cuda_event_release(start);
	return (result);
}
