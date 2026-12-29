/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registry of the streams and the events: the lists, the check of a
 * handle against its context, and the teardown with the context.  The calls
 * of the CUDA API are in cuda_stream.c and cuda_event.c.
 */
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "cuda_registry_internal.h"

static pthread_mutex_t sync_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sync_idle = PTHREAD_COND_INITIALIZER;

uint64_t
cuda_sync_now_ns(void)
{
	struct timespec now;

	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return ((uint64_t)now.tv_sec * CUDA_NS_PER_SECOND +
	    (uint64_t)now.tv_nsec);
}

CUresult
cuda_sync_enter(struct CUctx_st **context, const cuda_sync_ops **ops)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	*context = cuda_current_context();
	if (*context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	*ops = (*context)->device->provider->sync;
	if (*ops == NULL) {
		cuda_reason_set("the provider of this device has no stream "
		    "and event backend; select a provider that has one, for example "
	    "CUDA_NATIVE_BACKEND=fake");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	return (CUDA_SUCCESS);
}

/* One kind of handle: the list of its live handles and the word the
 * reasons call it.  The lists are under sync_lock. */
struct handle_list {
	struct cuda_sync_handle *head;
	const char *what;
};

static struct handle_list streams = { NULL, "stream" };
static struct handle_list events = { NULL, "event" };
/* Explicit destruction is no longer visible to callers once it starts.
 * Keep the handle on this list until its provider has released it. */
static struct handle_list retiring;

/* The link that holds the handle, or null.  Time: O(handles); Space: O(1). */
static struct cuda_sync_handle **
list_link_locked(struct handle_list *list, const void *handle)
{
	struct cuda_sync_handle **link;

	for (link = &list->head; *link != NULL; link = &(*link)->next)
		if ((void *)*link == handle)
			return (link);
	return (NULL);
}

/* The result for a handle that is not in the list, or is of another context;
 * the reason says which. */
static CUresult
list_refuse(const struct handle_list *list, int other_context)
{
	char reason[96];

	(void)snprintf(reason, sizeof(reason), other_context ?
	    "the %s belongs to another context than the current one" :
	    "the %s is not one this library made, or it was destroyed",
	    list->what);
	cuda_reason_set(reason);
	return (other_context ? CUDA_ERROR_INVALID_CONTEXT :
	    CUDA_ERROR_INVALID_HANDLE);
}

/* Explicit streams carry their owner even when another context is
 * current. Snapshot the immutable fields while destruction is excluded. */
struct stream_metadata {
	CUcontext owner;
	unsigned int flags;
	int priority;
};

static CUresult
stream_metadata(CUstream stream, struct stream_metadata *info)
{
	struct cuda_sync_handle **link;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (stream == NULL) {
		info->owner = cuda_current_context();
		if (info->owner == NULL)
			return (CUDA_ERROR_INVALID_CONTEXT);
		info->flags = CU_STREAM_DEFAULT;
		info->priority = CU_STREAM_PRIORITY_LEAST;
		return (CUDA_SUCCESS);
	}
	pthread_mutex_lock(&sync_lock);
	link = list_link_locked(&streams, stream);
	if (link == NULL)
		result = list_refuse(&streams, 0);
	else {
		info->owner = (*link)->context;
		info->flags = (*link)->flags;
		info->priority = stream->priority;
	}
	pthread_mutex_unlock(&sync_lock);
	return (result);
}

/* The registry lock protects the ID sequence and the current binding.
 * Explicit streams also require sync_lock to exclude destruction. */
static CUresult
stream_id_locked(unsigned long long *slot, unsigned long long *output)
{
	if (*slot == 0) {
		if (registry.last_stream_id == ULLONG_MAX)
			return (CUDA_ERROR_OUT_OF_MEMORY);
		*slot = ++registry.last_stream_id;
	}
	*output = *slot;
	return (CUDA_SUCCESS);
}

CUresult
cuStreamGetId(CUstream hStream, unsigned long long *streamId)
{
	struct cuda_sync_handle **link;
	CUcontext ctx;
	CUresult result;

	if (streamId == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_registry_lock);
	if (hStream == NULL) {
		ctx = cuda_current_context_locked();
		result = ctx == NULL ? CUDA_ERROR_INVALID_CONTEXT :
		    stream_id_locked(&ctx->default_stream_id, streamId);
	} else {
		pthread_mutex_lock(&sync_lock);
		link = list_link_locked(&streams, hStream);
		result = link == NULL ? CUDA_ERROR_INVALID_HANDLE :
		    stream_id_locked(&hStream->id, streamId);
		pthread_mutex_unlock(&sync_lock);
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

CUresult
cuStreamIsCapturing(CUstream hStream, CUstreamCaptureStatus *captureStatus)
{
	struct stream_metadata info;
	CUresult result;

	if (captureStatus == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = stream_metadata(hStream, &info);
	/* No native stream can currently enter graph capture. */
	if (result == CUDA_SUCCESS)
		*captureStatus = CU_STREAM_CAPTURE_STATUS_NONE;
	return (result);
}

CUresult
cuStreamGetCtx(CUstream hStream, CUcontext *pctx)
{
	struct stream_metadata info;
	CUresult result;

	if (pctx == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = stream_metadata(hStream, &info);
	if (result == CUDA_SUCCESS)
		*pctx = info.owner;
	return (result);
}

CUresult
cuStreamGetFlags(CUstream hStream, unsigned int *flags)
{
	struct stream_metadata info;
	CUresult result;

	if (flags == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = stream_metadata(hStream, &info);
	if (result == CUDA_SUCCESS)
		*flags = info.flags;
	return (result);
}

CUresult
cuStreamGetPriority(CUstream hStream, int *priority)
{
	struct stream_metadata info;
	CUresult result;

	if (priority == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = stream_metadata(hStream, &info);
	if (result == CUDA_SUCCESS)
		*priority = info.priority;
	return (result);
}

/* Retain a live handle until list_release(). A supplied context also
 * constrains which handle can be used. */
static CUresult
list_acquire(struct handle_list *list, void *handle,
    struct CUctx_st *context, struct cuda_sync_handle **entry)
{
	struct cuda_sync_handle **link;
	CUresult result = CUDA_SUCCESS;

	*entry = NULL;
	pthread_mutex_lock(&sync_lock);
	link = list_link_locked(list, handle);
	if (link == NULL)
		result = list_refuse(list, 0);
	else if (context != NULL && (*link)->context != context)
		result = list_refuse(list, 1);
	else {
		(*link)->busy++;
		*entry = *link;
	}
	pthread_mutex_unlock(&sync_lock);
	return (result);
}

static void
list_release(struct cuda_sync_handle *entry)
{
	pthread_mutex_lock(&sync_lock);
	entry->busy--;
	pthread_cond_broadcast(&sync_idle);
	pthread_mutex_unlock(&sync_lock);
}

static void
list_add(struct handle_list *list, struct cuda_sync_handle *entry)
{
	pthread_mutex_lock(&sync_lock);
	entry->next = list->head;
	list->head = entry;
	pthread_mutex_unlock(&sync_lock);
}

/* Take the handle of the context out of the list, once the calls that use it
 * are done: a second take of the same handle already finds it gone. */
static CUresult
list_take(struct handle_list *list, void *handle, struct CUctx_st *context,
    struct cuda_sync_handle **entry)
{
	struct cuda_sync_handle **link;
	CUresult result = CUDA_SUCCESS;

	*entry = NULL;
	pthread_mutex_lock(&sync_lock);
	link = list_link_locked(list, handle);
	if (link == NULL)
		result = list_refuse(list, 0);
	else if ((*link)->context != context)
		result = list_refuse(list, 1);
	else {
		*entry = *link;
		*link = (*entry)->next;
		(*entry)->next = retiring.head;
		retiring.head = *entry;
		while ((*entry)->busy > 0)
			pthread_cond_wait(&sync_idle, &sync_lock);
	}
	pthread_mutex_unlock(&sync_lock);
	return (result);
}

void
cuda_sync_retire(struct cuda_sync_handle *entry)
{
	struct cuda_sync_handle **link;

	pthread_mutex_lock(&sync_lock);
	link = list_link_locked(&retiring, entry);
	*link = entry->next;
	pthread_cond_broadcast(&sync_idle);
	pthread_mutex_unlock(&sync_lock);
	free(entry);
}

static bool
retiring_in_context_locked(const struct CUctx_st *context)
{
	const struct cuda_sync_handle *entry;

	for (entry = retiring.head; entry != NULL; entry = entry->next)
		if (entry->context == context)
			return (true);
	return (false);
}

/* Take every handle of the context out of the list and hand it to destroy,
 * which frees what the provider made for it and the handle. */
static void
list_drop_context(struct handle_list *list, struct CUctx_st *context,
    void (*destroy)(struct cuda_sync_handle *))
{
	struct cuda_sync_handle **link, *entry;

	pthread_mutex_lock(&sync_lock);
	for (;;) {
		for (link = &list->head; *link != NULL; link = &(*link)->next)
			if ((*link)->context == context)
				break;
		entry = *link;
		if (entry == NULL)
			break;
		*link = entry->next;
		while (entry->busy > 0)
			pthread_cond_wait(&sync_idle, &sync_lock);
		pthread_mutex_unlock(&sync_lock);
		destroy(entry);
		pthread_mutex_lock(&sync_lock);
	}
	pthread_mutex_unlock(&sync_lock);
}

CUresult
cuda_stream_acquire(CUstream stream, struct CUctx_st *context,
    struct CUstream_st **entry)
{
	CUresult result;

	*entry = NULL;
	if (stream == NULL)
		return (CUDA_SUCCESS);
	result = list_acquire(&streams, stream, context,
	    (struct cuda_sync_handle **)entry);
	return (result);
}

void
cuda_stream_release(struct CUstream_st *entry)
{
	if (entry != NULL)
		list_release(&entry->base);
}

CUresult
cuda_event_acquire(CUevent event, struct CUctx_st *context,
    struct CUevent_st **entry)
{
	*entry = NULL;
	if (event == NULL) {
		cuda_reason_set("the event handle is null");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	return (list_acquire(&events, event, context,
	    (struct cuda_sync_handle **)entry));
}

void
cuda_event_release(struct CUevent_st *entry)
{
	if (entry != NULL)
		list_release(&entry->base);
}

void
cuda_stream_add(struct CUstream_st *entry)
{
	list_add(&streams, &entry->base);
}

void
cuda_event_add(struct CUevent_st *entry)
{
	list_add(&events, &entry->base);
}

CUresult
cuda_stream_take(CUstream stream, struct CUctx_st *context,
    struct CUstream_st **entry)
{
	return (list_take(&streams, stream, context,
	    (struct cuda_sync_handle **)entry));
}

CUresult
cuda_event_take(CUevent event, struct CUctx_st *context,
    struct CUevent_st **entry)
{
	*entry = NULL;
	if (event == NULL) {
		cuda_reason_set("the event handle is null");
		return (CUDA_ERROR_INVALID_HANDLE);
	}
	return (list_take(&events, event, context,
	    (struct cuda_sync_handle **)entry));
}

CUresult
cuda_stream_run_begin(CUstream stream, struct CUctx_st *context,
    struct CUstream_st **held)
{
	const cuda_sync_ops *ops = context->device->provider->sync;
	CUresult result;

	result = cuda_stream_acquire(stream, context, held);
	if (result != CUDA_SUCCESS || ops == NULL)
		return (result);
	/* The null stream waits for every stream of the context: its
	 * provider call is the context's. */
	result = ops->stream_synchronize(context->provider_context,
	    *held != NULL ? (*held)->base.provider : NULL);
	if (result != CUDA_SUCCESS) {
		cuda_stream_release(*held);
		*held = NULL;
	}
	return (result);
}

/* The provider frees what it made for a stream or an event before the
 * handle is freed. */
static void
destroy_event(struct cuda_sync_handle *entry)
{
	(void)entry->context->device->provider->sync->event_destroy(
	    entry->provider);
	free(entry);
}

static void
destroy_stream(struct cuda_sync_handle *entry)
{
	(void)entry->context->device->provider->sync->stream_destroy(
	    entry->provider);
	free(entry);
}

/* Every stream and event of a context goes with it.  The events go first:
 * an event may hold its stream. */
void
cuda_sync_drop_context(struct CUctx_st *context)
{
	if (context->device->provider->sync == NULL)
		return;
	list_drop_context(&events, context, destroy_event);
	list_drop_context(&streams, context, destroy_stream);
	pthread_mutex_lock(&sync_lock);
	while (retiring_in_context_locked(context))
		pthread_cond_wait(&sync_idle, &sync_lock);
	pthread_mutex_unlock(&sync_lock);
}
