/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The streams of the driver API.  A stream is a queue of work of one
 * context that runs in the order it was queued; the work of two streams has
 * no order unless an event ties them (cuStreamWaitEvent).  The handles and
 * their checks are here; what it takes for the work of a stream to be done
 * is the provider's (cuda_sync_internal.h).
 */
#include <pthread.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_sync_internal.h"

static int
priority_clamp(const cuda_sync_ops *ops, int priority)
{
	if (priority > ops->least_priority)
		return (ops->least_priority);
	if (priority < ops->greatest_priority)
		return (ops->greatest_priority);
	return (priority);
}

CUresult
cuStreamCreateWithPriority(CUstream *phStream, unsigned int flags,
    int priority)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUstream_st *entry;
	CUresult result;

	if (phStream == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if ((flags & ~CUDA_STREAM_FLAGS_KNOWN) != 0) {
		cuda_reason_set("the stream flags are not ones this library "
		    "knows: pass CU_STREAM_DEFAULT or CU_STREAM_NON_BLOCKING");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	entry = calloc(1, sizeof(*entry));
	if (entry == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	entry->base.context = context;
	entry->base.flags = flags;
	entry->priority = priority_clamp(ops, priority);
	result = ops->stream_create(context->provider_context, entry->priority,
	    &entry->base.provider);
	if (result != CUDA_SUCCESS) {
		free(entry);
		return (result);
	}
	cuda_stream_add(entry);
	*phStream = entry;
	return (CUDA_SUCCESS);
}

CUresult
cuStreamCreate(CUstream *phStream, unsigned int flags)
{
	return (cuStreamCreateWithPriority(phStream, flags,
	    CU_STREAM_PRIORITY_LEAST));
}

CUresult
cuCtxGetStreamPriorityRange(int *leastPriority, int *greatestPriority)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	CUresult result;

	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (leastPriority != NULL)
		*leastPriority = ops->least_priority;
	if (greatestPriority != NULL)
		*greatestPriority = ops->greatest_priority;
	return (CUDA_SUCCESS);
}

CUresult
cuStreamDestroy(CUstream hStream)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUstream_st *entry;
	CUresult result;
	int cancel_state;

	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (hStream == NULL) {
		cuda_reason_set("the default stream cannot be destroyed");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cancel_state);
	result = cuda_stream_take(hStream, context, &entry);
	if (result == CUDA_SUCCESS) {
		result = ops->stream_destroy(entry->base.provider);
		cuda_sync_retire(&entry->base);
	}
	(void)pthread_setcancelstate(cancel_state, NULL);
	return (result);
}

CUresult
cuStreamSynchronize(CUstream hStream)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUstream_st *entry;
	CUresult result;

	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_stream_acquire(hStream, context, &entry);
	if (result != CUDA_SUCCESS)
		return (result);
	result = ops->stream_synchronize(context->provider_context,
	    entry != NULL ? entry->base.provider : NULL);
	cuda_stream_release(entry);
	return (result);
}

CUresult
cuStreamQuery(CUstream hStream)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUstream_st *entry;
	CUresult result;

	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_stream_acquire(hStream, context, &entry);
	if (result != CUDA_SUCCESS)
		return (result);
	result = ops->stream_query(context->provider_context,
	    entry != NULL ? entry->base.provider : NULL);
	cuda_stream_release(entry);
	return (result);
}

CUresult
cuStreamWaitEvent(CUstream hStream, CUevent hEvent, unsigned int flags)
{
	struct CUctx_st *context;
	const cuda_sync_ops *ops;
	struct CUstream_st *stream;
	struct CUevent_st *event;
	CUresult result;

	result = cuda_sync_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (flags != CU_EVENT_WAIT_DEFAULT) {
		cuda_reason_set("the wait flags are not ones this library "
		    "knows: pass 0");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	result = cuda_stream_acquire(hStream, context, &stream);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_event_acquire(hEvent, context, &event);
	if (result != CUDA_SUCCESS) {
		cuda_stream_release(stream);
		return (result);
	}
	/* An event that was never recorded is reached at once, as in the
	 * reference: the wait is a no-op. */
	if (__atomic_load_n(&event->recorded, __ATOMIC_ACQUIRE))
		result = ops->stream_wait_event(context->provider_context,
		    stream != NULL ? stream->base.provider : NULL, event->base.provider);
	cuda_event_release(event);
	cuda_stream_release(stream);
	return (result);
}

/* The mode is a calling-thread policy, independent of context bindings. */
CUresult
cuThreadExchangeStreamCaptureMode(CUstreamCaptureMode *mode)
{
	static _Thread_local CUstreamCaptureMode current =
	    CU_STREAM_CAPTURE_MODE_GLOBAL;
	CUstreamCaptureMode requested;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (mode == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	requested = *mode;
	if (requested != CU_STREAM_CAPTURE_MODE_GLOBAL &&
	    requested != CU_STREAM_CAPTURE_MODE_THREAD_LOCAL &&
	    requested != CU_STREAM_CAPTURE_MODE_RELAXED)
		return (CUDA_ERROR_INVALID_VALUE);
	*mode = current;
	current = requested;
	return (CUDA_SUCCESS);
}
