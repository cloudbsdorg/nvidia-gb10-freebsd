/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The NVRM provider, the streams and the events.  A launch of this provider
 * returns when the compute queue of the context is idle, so the work queued
 * on a stream is done when the call that queued it returns; a stream waits
 * for the queue, and an event is a slot of the semaphore pool of the
 * context: recording an event waits for the queue and then releases the slot
 * (the CPU signal of libnvrm), and waiting for an event waits on the slot.
 * The time of an event is the monotonic clock at the release.
 */
#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_internal.h"
#include "cuda_sync_internal.h"

/* The wait of an event has no deadline of its own. */
#define NVRM_SYNC_NO_DEADLINE UINT64_MAX
/* The value a slot holds before its event is recorded; each record
 * releases the slot to the next value. */
#define NVRM_SYNC_UNRECORDED 0

static pthread_mutex_t sem_lock = PTHREAD_MUTEX_INITIALIZER;
static cuda_nvrm_sem_api sem_api;
static int sem_api_ready;

void
cudaNvrmBindSemApi(const cuda_nvrm_sem_api *api)
{
	if (api == NULL)
		return;
	pthread_mutex_lock(&sem_lock);
	sem_api = *api;
	sem_api_ready = 1;
	pthread_mutex_unlock(&sem_lock);
}

static int
sem_bind_symbols(void *handle)
{
	int failed = 0;

#define	SBIND(field, type, name) do {					\
	sem_api.field = (type)dlsym(handle, name);			\
	if (sem_api.field == NULL)					\
		failed = 1;						\
} while (0)
	SBIND(pool_create, int (*)(nvrm_client *, const nvrm_sem_pool_params *,
	    nvrm_sem_pool **), "nvrm_sem_pool_create");
	SBIND(pool_destroy, void (*)(nvrm_sem_pool *), "nvrm_sem_pool_destroy");
	SBIND(pool_alloc, int (*)(nvrm_sem_pool *, nvrm_sem_slot **),
	    "nvrm_sem_pool_alloc");
	SBIND(pool_free, int (*)(nvrm_sem_pool *, nvrm_sem_slot *),
	    "nvrm_sem_pool_free");
	SBIND(pool_read, int (*)(nvrm_sem_pool *, nvrm_sem_slot *, uint64_t *),
	    "nvrm_sem_pool_read");
	SBIND(wait, int (*)(nvrm_sem_pool *, nvrm_sem_slot *, uint64_t,
	    uint64_t), "nvrm_sem_wait");
	SBIND(signal, int (*)(nvrm_sem_pool *, nvrm_sem_slot *, uint64_t),
	    "nvrm_sem_signal");
#undef	SBIND
	return (failed);
}

static void
sem_clear(void)
{
	memset(&sem_api, 0, sizeof(sem_api));
}

/* Load the semaphore calls of libnvrm once; 0 when they are bound. */
static int
sem_load(void)
{
	int rc;

	pthread_mutex_lock(&sem_lock);
	rc = cuda_nvrm_load_interface(&sem_api_ready, sem_bind_symbols,
	    sem_clear, "libnvrm has no semaphore interface (nvrm_sem_*): "
	    "events cannot run on this system");
	pthread_mutex_unlock(&sem_lock);
	return (rc);
}

/* One stream: the context it queues on. */
typedef struct nvrm_stream {
	nvrm_context *model;
} nvrm_stream;

/* One event: its slot, the value its last record released and the time of
 * that record.  The lock keeps the two together: a record changes them only
 * once the slot is released, and a wait or a query reads a pair that belongs
 * to one record. */
typedef struct nvrm_sync_event {
	nvrm_context *model;
	nvrm_sem_slot *slot;
	pthread_mutex_t lock;
	uint64_t value;
	uint64_t nanoseconds;
} nvrm_sync_event;

/* What the resource manager said about the last failure of the client of
 * the context, when it said anything. */
static const char *
client_message(const nvrm_context *model)
{
	if (cuda_nvrm_calls.client_errmsg == NULL || model->client == NULL)
		return (NULL);
	return (cuda_nvrm_calls.client_errmsg(model->client));
}

/*
 * A backend that has no OS event cannot wake a waiter: libnvrm stores the
 * value of a release and answers NVRM_E_NOTSUP for the wake, and answers
 * the same for a wait.  The resource manager of the driver is such a
 * backend.  A record releases the slot before the call returns, so the
 * answer for the wake is not a failure when the slot holds the value, and
 * the wait is over when the slot holds the value it waits for.  A slot that
 * does not hold the value is the failure libnvrm said.
 */
static int
slot_reached(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t value)
{
	uint64_t held = 0;

	if (sem_api.pool_read(pool, slot, &held) != NVRM_OK)
		return (0);
	return (held >= value);
}

/* The result of a signal or a wait with the rule above applied: the answer
 * for a missing wake is done when the slot holds the value, and any other
 * answer is the one libnvrm gave.  The one place of the rule. */
static int
notsup_done(int rc, nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t value)
{
	if (rc == NVRM_E_NOTSUP && slot_reached(pool, slot, value))
		return (NVRM_OK);
	return (rc);
}

/* The pool of the context, made by the first event. */
static CUresult
pool_get(nvrm_context *model, nvrm_sem_pool **pool)
{
	nvrm_sem_pool_params params;
	CUresult result = CUDA_SUCCESS;
	int rc;

	if (sem_load() != 0)
		return (CUDA_ERROR_NOT_SUPPORTED);
	pthread_mutex_lock(&model->queue_lock);
	if (model->sem_pool == NULL) {
		memset(&params, 0, sizeof(params));
		params.size = sizeof(params);
		rc = sem_api.pool_create(model->client, &params,
		    &model->sem_pool);
		if (rc != NVRM_OK) {
			model->sem_pool = NULL;
			result = cuda_nvrm_result(rc, client_message(model));
		}
	}
	*pool = model->sem_pool;
	pthread_mutex_unlock(&model->queue_lock);
	return (result);
}

void
cuda_nvrm_sync_context_close(nvrm_context *model)
{
	if (model->sem_pool == NULL || !sem_api_ready)
		return;
	sem_api.pool_destroy(model->sem_pool);
	model->sem_pool = NULL;
}

static CUresult
nvrm_stream_create(void *context, int priority, void **stream)
{
	nvrm_stream *created;

	(void)priority;
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->model = context;
	*stream = created;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_stream_destroy(void *stream)
{
	free(stream);
	return (CUDA_SUCCESS);
}

/* Every stream of a context runs on its one compute queue: a stream is
 * done when the queue is idle. */
static CUresult
nvrm_stream_synchronize(void *context, void *stream)
{
	(void)stream;
	return (cuda_nvrm_compute_wait_idle(context));
}

/* A launch returns when the queue is idle, so no work of a stream is
 * outstanding between calls. */
static CUresult
nvrm_stream_query(void *context, void *stream)
{
	(void)context;
	(void)stream;
	return (CUDA_SUCCESS);
}

/* An event that was recorded has been released by the CPU after the queue
 * was idle, so the wait of a stream for it is already satisfied. */
static CUresult
nvrm_stream_wait_event(void *context, void *stream, void *event)
{
	(void)context;
	(void)stream;
	(void)event;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_event_create(void *context, void **event)
{
	nvrm_context *model = context;
	nvrm_sync_event *created;
	nvrm_sem_pool *pool;
	CUresult result;
	int rc;

	result = pool_get(model, &pool);
	if (result != CUDA_SUCCESS)
		return (result);
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->model = model;
	created->value = NVRM_SYNC_UNRECORDED;
	pthread_mutex_init(&created->lock, NULL);
	pthread_mutex_lock(&model->queue_lock);
	rc = sem_api.pool_alloc(pool, &created->slot);
	pthread_mutex_unlock(&model->queue_lock);
	if (rc != NVRM_OK) {
		pthread_mutex_destroy(&created->lock);
		free(created);
		return (cuda_nvrm_result(rc, client_message(model)));
	}
	*event = created;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_event_destroy(void *event)
{
	nvrm_sync_event *owned = event;
	int rc;

	pthread_mutex_lock(&owned->model->queue_lock);
	rc = sem_api.pool_free(owned->model->sem_pool, owned->slot);
	pthread_mutex_unlock(&owned->model->queue_lock);
	pthread_mutex_destroy(&owned->lock);
	free(owned);
	return (cuda_nvrm_result(rc, "the semaphore slot of the event could "
	    "not be given back"));
}

/* A record releases the slot to the next value; the event takes the value
 * and the time only when the release was made, so an event whose release
 * failed still names the value its slot holds. */
static CUresult
nvrm_event_record(void *context, void *event, void *stream)
{
	nvrm_sync_event *recorded = event;
	uint64_t now;
	CUresult result;
	int rc;

	result = nvrm_stream_synchronize(context, stream);
	if (result != CUDA_SUCCESS)
		return (result);
	now = cuda_sync_now_ns();
	pthread_mutex_lock(&recorded->lock);
	rc = sem_api.signal(recorded->model->sem_pool, recorded->slot,
	    recorded->value + 1);
	rc = notsup_done(rc, recorded->model->sem_pool, recorded->slot,
	    recorded->value + 1);
	if (rc == NVRM_OK) {
		recorded->value++;
		recorded->nanoseconds = now;
	}
	pthread_mutex_unlock(&recorded->lock);
	return (cuda_nvrm_result(rc, rc == NVRM_E_NOTSUP ?
	    "the semaphore slot of the event could not be released: the "
	    "backend has no OS event and the slot does not hold the value" :
	    "the semaphore slot of the event could not be released"));
}

/* The value the last release of the event made. */
static uint64_t
event_value(nvrm_sync_event *event)
{
	uint64_t value;

	pthread_mutex_lock(&event->lock);
	value = event->value;
	pthread_mutex_unlock(&event->lock);
	return (value);
}

static CUresult
nvrm_event_synchronize(void *event)
{
	nvrm_sync_event *waited = event;
	uint64_t value;
	int rc;

	/* The wait is outside the lock: a record of the same event is not
	 * held up by it. */
	value = event_value(waited);
	rc = sem_api.wait(waited->model->sem_pool, waited->slot, value,
	    NVRM_SYNC_NO_DEADLINE);
	rc = notsup_done(rc, waited->model->sem_pool, waited->slot, value);
	return (cuda_nvrm_result(rc, rc == NVRM_E_NOTSUP ?
	    "the wait on the semaphore slot of the event failed: the backend "
	    "has no OS event to wait on and the slot does not hold the value; "
	    "record the event before waiting for it" :
	    "the wait on the semaphore slot of the event failed"));
}

static CUresult
nvrm_event_query(void *event)
{
	nvrm_sync_event *asked = event;
	uint64_t value = 0;
	int rc;

	rc = sem_api.pool_read(asked->model->sem_pool, asked->slot, &value);
	if (rc != NVRM_OK)
		return (cuda_nvrm_result(rc, "the semaphore slot of the event "
		    "could not be read"));
	return (value >= event_value(asked) ? CUDA_SUCCESS :
	    CUDA_ERROR_NOT_READY);
}

static CUresult
nvrm_event_time(void *event, uint64_t *nanoseconds)
{
	nvrm_sync_event *asked = event;

	pthread_mutex_lock(&asked->lock);
	*nanoseconds = asked->nanoseconds;
	pthread_mutex_unlock(&asked->lock);
	return (CUDA_SUCCESS);
}

const cuda_sync_ops cuda_nvrm_sync_ops = {
	/* All streams share the same native compute queue priority. */
	.least_priority = CU_STREAM_PRIORITY_LEAST,
	.greatest_priority = CU_STREAM_PRIORITY_LEAST,
	.stream_create = nvrm_stream_create,
	.stream_destroy = nvrm_stream_destroy,
	.stream_synchronize = nvrm_stream_synchronize,
	.stream_query = nvrm_stream_query,
	.stream_wait_event = nvrm_stream_wait_event,
	.event_create = nvrm_event_create,
	.event_destroy = nvrm_event_destroy,
	.event_record = nvrm_event_record,
	.event_synchronize = nvrm_event_synchronize,
	.event_query = nvrm_event_query,
	.event_time = nvrm_event_time
};
