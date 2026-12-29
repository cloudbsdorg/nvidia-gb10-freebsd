/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Query and synchronize observe an event from a different current device.
 */
#include <stdbool.h>

#include "cuda_registry_internal.h"
#include "stream_waiter.h"

enum test_device {
	EVENT_DEVICE,
	OBSERVER_DEVICE,
};

/* The observer's provider need not implement events. */
static void
check_observer_without_sync(cudaEvent_t event)
{
	struct CUctx_st *context;
	const cuda_provider *saved;
	cuda_provider provider;

	context = cuda_current_context();
	CHECK(context != NULL);
	if (context == NULL)
		return;
	saved = context->device->provider;
	provider = *saved;
	provider.sync = NULL;
	context->device->provider = &provider;
	CHECK_EQ(cudaEventQuery(event), cudaSuccess);
	CHECK_EQ(cudaEventSynchronize(event), cudaSuccess);
	context->device->provider = saved;
	(void)cudaGetLastError();
}

static CUresult
refuse_event_observation(void *event)
{
	(void)event;
	return (CUDA_ERROR_INVALID_VALUE);
}

static void
check_owner_observation_error(cuda_device *owner, cudaEvent_t event)
{
	const cuda_provider *saved = owner->provider;
	cuda_provider provider = *saved;
	cuda_sync_ops operations = *saved->sync;

	operations.event_query = refuse_event_observation;
	operations.event_synchronize = refuse_event_observation;
	provider.sync = &operations;
	owner->provider = &provider;
	FAILS(cudaEventQuery(event), cudaErrorInvalidValue);
	FAILS(cudaEventSynchronize(event), cudaErrorInvalidValue);
	owner->provider = saved;
}

static void
check_query(void)
{
	cudaEvent_t event = NULL;
	struct CUctx_st *owner;

	CHECK_EQ(cudaSetDevice(EVENT_DEVICE), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&event), cudaSuccess);
	owner = cuda_current_context();
	CHECK(owner != NULL);
	CHECK_EQ(cudaSetDevice(OBSERVER_DEVICE), cudaSuccess);
	CHECK_EQ(cudaEventQuery(event), cudaSuccess);
	check_observer_without_sync(event);
	FAILS(cudaEventRecord(event, NULL), cudaErrorInvalidResourceHandle);

	CHECK_EQ(cudaSetDevice(EVENT_DEVICE), cudaSuccess);
	cuda_fake_sync_hold(1);
	CHECK_EQ(cudaEventRecord(event, NULL), cudaSuccess);
	CHECK_EQ(cudaSetDevice(OBSERVER_DEVICE), cudaSuccess);
	CHECK_EQ(cudaEventQuery(event), cudaErrorNotReady);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	cuda_fake_sync_release();
	CHECK_EQ(cudaEventQuery(event), cudaSuccess);
	FAILS(cudaEventQuery(NULL), cudaErrorInvalidResourceHandle);
	if (owner != NULL)
		check_owner_observation_error(owner->device, event);

	CHECK_EQ(cudaSetDevice(EVENT_DEVICE), cudaSuccess);
	CHECK_EQ(cudaEventDestroy(event), cudaSuccess);
	FAILS(cudaEventQuery(event), cudaErrorInvalidResourceHandle);
}

static cudaError_t
sync_from_observer(struct waiter *waiter)
{
	cudaError_t status = cudaSetDevice(OBSERVER_DEVICE);

	if (status != cudaSuccess)
		return (status);
	return (cudaEventSynchronize(waiter->event));
}

static void
check_synchronize(void)
{
	cudaEvent_t event = NULL;
	struct waiter wait = { 0 };

	CHECK_EQ(cudaSetDevice(EVENT_DEVICE), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&event), cudaSuccess);
	CHECK_EQ(cudaSetDevice(OBSERVER_DEVICE), cudaSuccess);
	CHECK_EQ(cudaEventSynchronize(event), cudaSuccess);

	CHECK_EQ(cudaSetDevice(EVENT_DEVICE), cudaSuccess);
	cuda_fake_sync_hold(1);
	CHECK_EQ(cudaEventRecord(event, NULL), cudaSuccess);
	wait.event = event;
	waiter_start(&wait, sync_from_observer);
	settle();
	CHECK_EQ(waiter_through(&wait), 0);
	cuda_fake_sync_release();
	waiter_join(&wait);
	CHECK_EQ(wait.result, cudaSuccess);
	FAILS(cudaEventSynchronize(NULL), cudaErrorInvalidResourceHandle);

	CHECK_EQ(cudaEventDestroy(event), cudaSuccess);
	FAILS(cudaEventSynchronize(event), cudaErrorInvalidResourceHandle);
}

/* Hold provider destruction after the public handle has been removed. */
static pthread_mutex_t retirement_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t retirement_changed = PTHREAD_COND_INITIALIZER;
static bool retiring_event;
static bool destroy_finished;
static bool allow_retirement;

static CUresult
hold_event_destroy(void *event)
{
	pthread_mutex_lock(&retirement_lock);
	retiring_event = true;
	pthread_cond_broadcast(&retirement_changed);
	while (!allow_retirement)
		pthread_cond_wait(&retirement_changed, &retirement_lock);
	pthread_mutex_unlock(&retirement_lock);
	return (cuda_fake_sync_ops.event_destroy(event));
}

static cudaError_t
destroy_on_owner(struct waiter *waiter)
{
	cudaError_t status = cudaSetDevice(EVENT_DEVICE);

	if (status == cudaSuccess)
		status = cudaEventDestroy(waiter->event);
	pthread_mutex_lock(&retirement_lock);
	destroy_finished = true;
	pthread_cond_broadcast(&retirement_changed);
	pthread_mutex_unlock(&retirement_lock);
	return (status);
}

static cudaError_t
reset_owner(struct waiter *waiter)
{
	cudaError_t status = cudaSetDevice(EVENT_DEVICE);

	(void)waiter;
	if (status != cudaSuccess)
		return (status);
	return (cudaDeviceReset());
}

/* Give the reset thread up to one second to enter teardown. */
enum { RESET_ENTRY_POLLS = 20 };

static bool
reset_entered(cuda_device *device, struct waiter *reset)
{
	bool closing;

	for (unsigned attempt = 0; attempt < RESET_ENTRY_POLLS; attempt++) {
		pthread_mutex_lock(&cuda_registry_lock);
		closing = device->closing != 0;
		pthread_mutex_unlock(&cuda_registry_lock);
		if (closing || waiter_through(reset))
			return (true);
		settle();
	}
	return (false);
}

static void
check_retirement(void)
{
	struct waiter destroy = { 0 }, reset = { 0 };
	struct CUctx_st *context;
	const cuda_provider *saved;
	cuda_provider provider;
	cuda_sync_ops operations;
	cuda_device *device;
	int result;

	CHECK_EQ(cudaSetDevice(EVENT_DEVICE), cudaSuccess);
	CHECK_EQ(cudaEventCreate(&destroy.event), cudaSuccess);
	context = cuda_current_context();
	CHECK(context != NULL && destroy.event != NULL);
	if (context == NULL || destroy.event == NULL)
		return;
	device = context->device;
	saved = device->provider;
	provider = *saved;
	operations = *saved->sync;
	operations.event_destroy = hold_event_destroy;
	provider.sync = &operations;
	device->provider = &provider;

	destroy.call = destroy_on_owner;
	result = pthread_create(&destroy.thread, NULL, waiter_main, &destroy);
	CHECK_EQ(result, 0);
	if (result != 0) {
		device->provider = saved;
		CHECK_EQ(cudaEventDestroy(destroy.event), cudaSuccess);
		return;
	}
	pthread_mutex_lock(&retirement_lock);
	while (!retiring_event && !destroy_finished)
		pthread_cond_wait(&retirement_changed, &retirement_lock);
	pthread_mutex_unlock(&retirement_lock);
	CHECK(retiring_event);
	if (!retiring_event) {
		waiter_join(&destroy);
		device->provider = saved;
		return;
	}
	FAILS(cudaEventQuery(destroy.event), cudaErrorInvalidResourceHandle);

	reset.call = reset_owner;
	result = pthread_create(&reset.thread, NULL, waiter_main, &reset);
	CHECK_EQ(result, 0);
	if (result == 0) {
		CHECK(reset_entered(device, &reset));
		settle();
		CHECK_EQ(waiter_through(&reset), 0);
	}

	pthread_mutex_lock(&retirement_lock);
	allow_retirement = true;
	pthread_cond_broadcast(&retirement_changed);
	pthread_mutex_unlock(&retirement_lock);
	waiter_join(&destroy);
	CHECK_EQ(destroy.result, cudaSuccess);
	if (result == 0) {
		waiter_join(&reset);
		CHECK_EQ(reset.result, cudaSuccess);
	}
	device->provider = saved;
}

int
main(void)
{
	check_query();
	check_synchronize();
	check_retirement();
	return (t_done("cross-device event observer"));
}
