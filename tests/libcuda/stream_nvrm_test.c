/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * stream_nvrm_test.c - the streams and the events of the nvrm provider
 * against a scripted semaphore and compute interface of libnvrm: what each
 * call asks of the semaphore pool and of the queue, and the result of every
 * failure the interface can answer with.  No driver, no hardware.
 *
 * The provider's sync backend is called directly (it is not exported): the
 * context is the one the library makes for its own tests.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_nvrm_compute.h"
#include "cuda_nvrm_internal.h"
#include "cuda_nvrm_sem.h"
#include "cuda_sync_internal.h"
#include "t.h"

/* The slots the scripted pool holds: the tests of this file allocate more
 * than four events between them, and a slot is never handed out twice. */
#define SLOTS 8

static struct {
	int fail_create, fail_alloc, fail_free, fail_read, fail_wait;
	int fail_signal, hold_signal, no_event;
	unsigned pools, destroyed, allocs, frees, waits, signals;
	uint64_t values[SLOTS];
	uint64_t last_wait_value, last_wait_ns, last_signal_value;
	unsigned next;
	int compute_fail;
	unsigned compute_waits;
} script;

static int
s_pool_create(nvrm_client *cl, const nvrm_sem_pool_params *p,
    nvrm_sem_pool **poolp)
{
	(void)cl;
	if (script.fail_create != 0)
		return (script.fail_create);
	CHECK_EQ(p->size, sizeof(*p));
	script.pools++;
	*poolp = (nvrm_sem_pool *)&script;
	return (NVRM_OK);
}

static void
s_pool_destroy(nvrm_sem_pool *pool)
{
	(void)pool;
	script.destroyed++;
}

static int
s_pool_alloc(nvrm_sem_pool *pool, nvrm_sem_slot **slotp)
{
	(void)pool;
	if (script.fail_alloc != 0)
		return (script.fail_alloc);
	if (script.next >= SLOTS)
		return (NVRM_E_NOSLOT);
	script.allocs++;
	*slotp = (nvrm_sem_slot *)&script.values[script.next++];
	return (NVRM_OK);
}

static int
s_pool_free(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	(void)pool;
	(void)slot;
	script.frees++;
	return (script.fail_free);
}

static int
s_pool_read(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t *value)
{
	(void)pool;
	if (script.fail_read != 0)
		return (script.fail_read);
	*value = *(uint64_t *)slot;
	return (NVRM_OK);
}

static int
s_wait(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t value,
    uint64_t timeout_ns)
{
	(void)pool;
	(void)slot;
	script.waits++;
	script.last_wait_value = value;
	script.last_wait_ns = timeout_ns;
	/* A pool with no OS event cannot be waited for, whatever it holds. */
	if (script.no_event)
		return (NVRM_E_NOTSUP);
	return (script.fail_wait);
}

/* The scripted signal is called by several threads in the record stress. */
static pthread_mutex_t script_lock = PTHREAD_MUTEX_INITIALIZER;

static int
s_signal(nvrm_sem_pool *pool, nvrm_sem_slot *slot, uint64_t value)
{
	int rc = NVRM_OK;

	(void)pool;
	pthread_mutex_lock(&script_lock);
	script.signals++;
	script.last_signal_value = value;
	if (script.fail_signal != 0)
		rc = script.fail_signal;
	else if (!script.hold_signal)
		*(uint64_t *)slot = value;
	/* A pool with no OS event stores the value and says the wake did not
	 * happen (nvrm_sem(3)). */
	if (rc == NVRM_OK && script.no_event)
		rc = NVRM_E_NOTSUP;
	pthread_mutex_unlock(&script_lock);
	return (rc);
}

static const cuda_nvrm_sem_api scripted = {
	.pool_create = s_pool_create, .pool_destroy = s_pool_destroy,
	.pool_alloc = s_pool_alloc, .pool_free = s_pool_free,
	.pool_read = s_pool_read, .wait = s_wait, .signal = s_signal
};

/* The compute queue is scripted too, so that a stream can be seen to wait
 * for it. */
static int
c_open(nvrm_client *cl, const nvrm_device *dev, nvrm_compute **cp)
{
	(void)cl;
	(void)dev;
	*cp = (nvrm_compute *)&script;
	return (NVRM_OK);
}

static int
c_close(nvrm_compute *c)
{
	(void)c;
	return (NVRM_OK);
}

static int
c_wait(nvrm_compute *c, uint64_t timeout_ns)
{
	(void)c;
	CHECK_EQ(timeout_ns, UINT64_MAX);
	script.compute_waits++;
	return (script.compute_fail);
}

static const char *
c_errmsg(const nvrm_compute *c)
{
	(void)c;
	return ("the scripted queue failed");
}

static const cuda_nvrm_compute_api compute_scripted = {
	.open = c_open, .close = c_close, .wait = c_wait, .errmsg = c_errmsg
};

static const cuda_sync_ops *ops;
static void *context;

static void
check_no_interface(void)
{
	void *event = NULL;

	/* No semaphore interface: the library names none and none is bound. */
	setenv("CUDA_NATIVE_NVRM_LIBRARY", "/nonexistent/libnvrm.so.1", 1);
	CHECK_EQ(ops->event_create(context, &event), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(event == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "/nonexistent/libnvrm.so.1") !=
	    NULL);
	/* A libnvrm without the calls: libc has no nvrm_sem_pool_create. */
	setenv("CUDA_NATIVE_NVRM_LIBRARY", "libc.so.7", 1);
	CHECK_EQ(ops->event_create(context, &event), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "nvrm_sem_*") != NULL);
	unsetenv("CUDA_NATIVE_NVRM_LIBRARY");
}

static void
check_pool_failures(void)
{
	void *event = NULL;

	script.fail_create = NVRM_E_NOMEM;
	CHECK_EQ(ops->event_create(context, &event), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(event == NULL);
	script.fail_create = NVRM_E_DENIED;
	CHECK_EQ(ops->event_create(context, &event), CUDA_ERROR_INVALID_VALUE);
	script.fail_create = 0;
	script.fail_alloc = NVRM_E_NOSLOT;
	CHECK_EQ(ops->event_create(context, &event), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(event == NULL);
	script.fail_alloc = 0;
	CHECK_EQ(script.pools, 1);
}

static void
check_event(void)
{
	void *event = NULL, *second = NULL, *stream = NULL;
	uint64_t ns = 0, first_ns;
	unsigned signals;

	CHECK_EQ(ops->event_create(context, &event), CUDA_SUCCESS);
	CHECK(event != NULL);
	CHECK_EQ(script.pools, 1);	/* the pool of the context, made once */
	CHECK_EQ(ops->stream_create(context, 0, &stream), CUDA_SUCCESS);
	/* Record: the queue is idle, then the slot is released to 1. */
	CHECK_EQ(ops->event_record(context, event, stream), CUDA_SUCCESS);
	CHECK_EQ(script.last_signal_value, 1);
	CHECK_EQ(ops->event_query(event), CUDA_SUCCESS);
	CHECK_EQ(ops->event_synchronize(event), CUDA_SUCCESS);
	CHECK_EQ(script.last_wait_value, 1);
	CHECK_EQ(script.last_wait_ns, UINT64_MAX);
	CHECK_EQ(ops->event_time(event, &first_ns), CUDA_SUCCESS);
	CHECK(first_ns != 0);
	/* A second record releases to the next value, and the time moves on
	 * (the clock never goes back). */
	CHECK_EQ(ops->event_record(context, event, NULL), CUDA_SUCCESS);
	CHECK_EQ(script.last_signal_value, 2);
	CHECK_EQ(ops->event_time(event, &ns), CUDA_SUCCESS);
	CHECK(ns >= first_ns);
	/* A release the CPU has not made yet: not reached. */
	script.hold_signal = 1;
	signals = script.signals;
	CHECK_EQ(ops->event_record(context, event, stream), CUDA_SUCCESS);
	CHECK_EQ(script.signals, signals + 1);
	CHECK_EQ(ops->event_query(event), CUDA_ERROR_NOT_READY);
	script.hold_signal = 0;
	CHECK_EQ(ops->event_record(context, event, stream), CUDA_SUCCESS);
	CHECK_EQ(ops->event_query(event), CUDA_SUCCESS);
	/* A second event takes the next slot. */
	CHECK_EQ(ops->event_create(context, &second), CUDA_SUCCESS);
	/* The slot holds 0 and the event waits for 0: nothing to wait for. */
	CHECK_EQ(ops->event_query(second), CUDA_SUCCESS);
	CHECK_EQ(script.allocs, 2);
	CHECK_EQ(ops->stream_wait_event(context, stream, event), CUDA_SUCCESS);
	CHECK_EQ(ops->stream_query(context, stream), CUDA_SUCCESS);
	CHECK_EQ(ops->event_destroy(second), CUDA_SUCCESS);
	CHECK_EQ(ops->event_destroy(event), CUDA_SUCCESS);
	CHECK_EQ(script.frees, 2);
	CHECK_EQ(ops->stream_destroy(stream), CUDA_SUCCESS);
}

static void
check_failures(void)
{
	void *event = NULL;
	unsigned waits;

	CHECK_EQ(ops->event_create(context, &event), CUDA_SUCCESS);
	script.fail_signal = NVRM_E_LOST;
	CHECK_EQ(ops->event_record(context, event, NULL), CUDA_ERROR_UNKNOWN);
	CHECK(strstr(cudaNativeFailureReason(), "released") != NULL);
	script.fail_signal = 0;
	CHECK_EQ(ops->event_record(context, event, NULL), CUDA_SUCCESS);
	/* A release that failed after a good record leaves the event as that
	 * record made it: a wait and a query still name the value the slot
	 * holds, and the time is the time of the good record. */
	{
		uint64_t before = 0, after = 0;

		CHECK_EQ(ops->event_time(event, &before), CUDA_SUCCESS);
		script.fail_signal = NVRM_E_LOST;
		CHECK_EQ(ops->event_record(context, event, NULL),
		    CUDA_ERROR_UNKNOWN);
		script.fail_signal = 0;
		CHECK_EQ(ops->event_time(event, &after), CUDA_SUCCESS);
		CHECK_EQ(after, before);
		CHECK_EQ(ops->event_query(event), CUDA_SUCCESS);
		CHECK_EQ(ops->event_synchronize(event), CUDA_SUCCESS);
		CHECK_EQ(script.last_wait_value, script.last_signal_value - 1);
	}
	script.fail_wait = NVRM_E_LOST;
	CHECK_EQ(ops->event_synchronize(event), CUDA_ERROR_UNKNOWN);
	CHECK(strstr(cudaNativeFailureReason(), "wait on the semaphore") !=
	    NULL);
	script.fail_wait = 0;
	script.fail_read = NVRM_E_LOST;
	CHECK_EQ(ops->event_query(event), CUDA_ERROR_UNKNOWN);
	CHECK(strstr(cudaNativeFailureReason(), "could not be read") != NULL);
	script.fail_read = 0;
	/* A queue that fails: the record does not release the slot. */
	waits = script.compute_waits;
	script.compute_fail = NVRM_E_LOST;
	CHECK_EQ(ops->stream_synchronize(context, NULL),
	    CUDA_ERROR_LAUNCH_FAILED);
	CHECK_EQ(script.compute_waits, waits + 1);
	CHECK_EQ(ops->event_record(context, event, NULL),
	    CUDA_ERROR_LAUNCH_FAILED);
	script.compute_fail = 0;
	script.fail_free = NVRM_E_INVAL;
	CHECK_EQ(ops->event_destroy(event), CUDA_ERROR_INVALID_VALUE);
	script.fail_free = 0;
}

/* The backend of the resource manager has no OS event: the pool stores
 * every release and cannot wake a waiter, and the event is still released
 * and reached.  A release that was not stored, or a slot that has not reached
 * the value, is not made a success. */
static void
check_no_os_event(void)
{
	void *event = NULL;
	uint64_t before = 0, after = 0;
	unsigned slot;

	script.no_event = 1;
	CHECK_EQ(ops->event_create(context, &event), CUDA_SUCCESS);
	slot = script.next - 1;		/* the slot this event was given */
	CHECK_EQ(ops->event_record(context, event, NULL), CUDA_SUCCESS);
	CHECK_EQ(script.last_signal_value, 1);
	CHECK_EQ(ops->event_query(event), CUDA_SUCCESS);
	CHECK_EQ(ops->event_synchronize(event), CUDA_SUCCESS);
	CHECK_EQ(ops->event_time(event, &before), CUDA_SUCCESS);
	CHECK(before != 0);
	CHECK_EQ(ops->event_record(context, event, NULL), CUDA_SUCCESS);
	CHECK_EQ(script.last_signal_value, 2);
	CHECK_EQ(ops->event_synchronize(event), CUDA_SUCCESS);
	/* A release the pool did not store is refused, with the reason, and
	 * the event keeps its record. */
	script.hold_signal = 1;
	CHECK_EQ(ops->event_record(context, event, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "released") != NULL);
	script.hold_signal = 0;
	CHECK_EQ(ops->event_time(event, &after), CUDA_SUCCESS);
	CHECK(after >= before);
	CHECK_EQ(ops->event_query(event), CUDA_SUCCESS);
	/* A wait that finds the slot short of the value says so. */
	CHECK_EQ(script.values[slot], 2);
	script.values[slot] = 0;
	CHECK_EQ(ops->event_synchronize(event), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "wait on the semaphore") !=
	    NULL);
	/* A slot that cannot be read cannot be told reached. */
	script.values[slot] = 2;
	script.fail_read = NVRM_E_LOST;
	CHECK_EQ(ops->event_synchronize(event), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "wait on the semaphore") !=
	    NULL);
	script.fail_read = 0;
	script.no_event = 0;
	CHECK_EQ(ops->event_destroy(event), CUDA_SUCCESS);
}

/* The threads of the record stress and the records each makes. */
#define RECORD_THREADS 4
#define RECORD_ROUNDS 100

static void *
record_main(void *argument)
{
	void *event = argument;
	int round;

	for (round = 0; round < RECORD_ROUNDS; round++)
		if (ops->event_record(context, event, NULL) != CUDA_SUCCESS)
			t_fails++;
	return (NULL);
}

/* Several threads record one event: no value is lost or signalled twice. */
static void
check_record_threads(void)
{
	pthread_t threads[RECORD_THREADS];
	void *event = NULL;
	uint64_t first;
	int i;

	CHECK_EQ(ops->event_create(context, &event), CUDA_SUCCESS);
	CHECK_EQ(ops->event_record(context, event, NULL), CUDA_SUCCESS);
	first = script.last_signal_value;
	for (i = 0; i < RECORD_THREADS; i++)
		CHECK_EQ(pthread_create(&threads[i], NULL, record_main, event), 0);
	for (i = 0; i < RECORD_THREADS; i++)
		CHECK_EQ(pthread_join(threads[i], NULL), 0);
	CHECK_EQ(script.last_signal_value, first + RECORD_THREADS * RECORD_ROUNDS);
	CHECK_EQ(ops->event_query(event), CUDA_SUCCESS);
	CHECK_EQ(ops->event_destroy(event), CUDA_SUCCESS);
}

int
main(void)
{
	void *stream = NULL;
	unsigned before;

	ops = cuda_nvrm_test_sync_ops();
	CHECK(ops != NULL);
	CHECK_EQ(cuda_nvrm_test_context(&context), CUDA_SUCCESS);
	check_no_interface();
	cudaNvrmBindSemApi(NULL);	/* a null table binds nothing */
	cudaNvrmBindSemApi(&scripted);
	cudaNvrmBindComputeApi(&compute_scripted);
	check_pool_failures();
	check_event();
	/* A context with no compute queue has nothing to wait for. */
	before = script.compute_waits;
	CHECK_EQ(ops->stream_create(context, 0, &stream), CUDA_SUCCESS);
	CHECK_EQ(ops->stream_synchronize(context, stream), CUDA_SUCCESS);
	CHECK_EQ(script.compute_waits, before);
	CHECK_EQ(ops->stream_destroy(stream), CUDA_SUCCESS);
	/* The queue of the context, as a module load opens it. */
	((nvrm_context *)context)->compute = (nvrm_compute *)&script;
	check_failures();
	check_no_os_event();
	check_record_threads();
	/* The pool goes with the context. */
	CHECK_EQ(script.destroyed, 0);
	CHECK_EQ(cuda_nvrm_test_destroy(context), CUDA_SUCCESS);
	CHECK_EQ(script.destroyed, 1);
	return (t_done("stream_nvrm_test"));
}
