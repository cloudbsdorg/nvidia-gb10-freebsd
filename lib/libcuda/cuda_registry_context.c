/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registry, the contexts: the primary context of a device (retain and
 * release), the contexts the caller created and the lookup of a context.
 * The bindings of each thread live in cuda_context_stack.c.
 */
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_registry_internal.h"

cuda_device *
cuda_context_lookup_locked(const void *context)
{
	cuda_context *created;
	unsigned i;
	cuda_device *device;

	for (i = 0; i < registry.physical_count; i++) {
		device = &registry.physical[i];
		if (&device->primary_state != context)
			continue;
		if (device->primary_state.magic == CUDA_NATIVE_CONTEXT_MAGIC &&
		    device->primary_state.references != 0)
			return (device);
		return (NULL);
	}
	for (created = registry.created; created != NULL; created = created->next)
		if (&created->state == context) {
			if (created->state.magic == CUDA_NATIVE_CONTEXT_MAGIC &&
			    created->state.references != 0)
				return (created->state.device);
			return (NULL);
		}
	return (NULL);
}

static CUresult primary_retain_body(CUcontext *context, cuda_device *device);

/* The wait for a teardown is not cancelled with the lock held: a cancel is
 * acted on when the call is done, like the other calls that change the
 * registry. */
CUresult
cuda_registry_primary_retain(CUcontext *context, cuda_device *device)
{
	CUresult result;
	int old;

	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
	result = primary_retain_body(context, device);
	(void)pthread_setcancelstate(old, &old);
	return (result);
}

static CUresult
primary_retain_body(CUcontext *context, cuda_device *device)
{
	CUresult result = CUDA_SUCCESS;
	void *provider_context = NULL;

	pthread_mutex_lock(&cuda_registry_lock);
	/* The teardown of the last release is not over: the retain starts
	 * after it, on a context nothing of the old one is left in. */
	while (device->closing)
		cuda_registry_wait_nocancel(&cuda_registry_idle, &cuda_registry_lock);
	if (device->primary_state.references == UINT_MAX) {
		result = CUDA_ERROR_OUT_OF_MEMORY;
	} else {
		if (device->primary_state.references == 0) {
			/* The first reference opens what the context needs:
			 * an RM client and a device for the nvrm provider,
			 * a synthetic model for the fake one.  A provider
			 * that fails here fails the retain: the context is
			 * not created without what it needs. */
			if (device->provider->mem != NULL) {
				result = device->provider->mem->context_create(
				    device->physical_index, &provider_context);
				if (result != CUDA_SUCCESS) {
					pthread_mutex_unlock(&cuda_registry_lock);
					return (result);
				}
			}
			device->primary_state.magic = CUDA_NATIVE_CONTEXT_MAGIC;
			device->primary_state.device = device;
			device->primary_state.provider_context = provider_context;
		}
		device->primary_state.references++;
		*context = &device->primary_state;
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

/* Reset the retained primary in place. The caller must quiesce users
 * before reset. Serialize retain, release and reset across teardown. */
static CUresult
primary_reset(cuda_device *device)
{
	struct CUctx_st *ctx = &device->primary_state;
	const cuda_mem_ops *ops = device->provider->mem;
	void *replacement = NULL, *old;
	CUresult result = CUDA_SUCCESS;

	pthread_mutex_lock(&cuda_registry_lock);
	while (device->closing)
		cuda_registry_wait_nocancel(&cuda_registry_idle, &cuda_registry_lock);
	if (ctx->references == 0) {
		pthread_mutex_unlock(&cuda_registry_lock);
		return (CUDA_SUCCESS);
	}
	/* Keep the old context usable if opening its replacement fails. */
	if (ops != NULL)
		result = ops->context_create(device->physical_index, &replacement);
	if (result != CUDA_SUCCESS) {
		pthread_mutex_unlock(&cuda_registry_lock);
		return (result);
	}
	device->closing = 1;
	old = ctx->provider_context;
	pthread_mutex_unlock(&cuda_registry_lock);
	cuda_registry_release_allocations(ctx);
	if (old != NULL && ops != NULL)
		(void)ops->context_destroy(old);
	pthread_mutex_lock(&cuda_registry_lock);
	ctx->provider_context = replacement;
	ctx->cache_preference = CU_FUNC_CACHE_PREFER_NONE;
	ctx->default_stream_id = 0;
	device->closing = 0;
	pthread_cond_broadcast(&cuda_registry_idle);
	pthread_mutex_unlock(&cuda_registry_lock);
	return (CUDA_SUCCESS);
}

CUresult
cuDevicePrimaryCtxReset(CUdevice dev)
{
	CUresult result = cuda_registry_result();
	cuda_device *device;
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	device = cuda_registry_get(dev);
	if (device == NULL)
		return (CUDA_ERROR_INVALID_DEVICE);
	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
	result = primary_reset(device);
	(void)pthread_setcancelstate(old, &old);
	return (result);
}

static CUresult primary_release_body(cuda_device *device);

/* The teardown is not cancelled half way: the device would stay closing. */
CUresult
cuda_registry_primary_release(cuda_device *device)
{
	CUresult result;
	int old;

	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
	result = primary_release_body(device);
	(void)pthread_setcancelstate(old, &old);
	return (result);
}

static CUresult
primary_release_body(cuda_device *device)
{
	CUresult result = CUDA_SUCCESS;
	void *provider_context = NULL;
	int teardown = 0;

	pthread_mutex_lock(&cuda_registry_lock);
	while (device->closing)
		cuda_registry_wait_nocancel(&cuda_registry_idle, &cuda_registry_lock);
	if (device->primary_state.references == 0) {
		result = CUDA_ERROR_INVALID_CONTEXT;
	} else {
		device->primary_state.references--;
		if (device->primary_state.references == 0) {
			device->primary_state.magic = 0;
			device->primary_state.id = 0;
			device->primary_state.default_stream_id = 0;
			device->primary_state.cache_preference = CU_FUNC_CACHE_PREFER_NONE;
			provider_context = device->primary_state.provider_context;
			device->primary_state.provider_context = NULL;
			cuda_context_unbind_locked(&device->primary_state);
			device->closing = 1;
			teardown = 1;
		}
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	if (result != CUDA_SUCCESS)
		return (result);
	if (!teardown)
		return (result);
	/* The allocations go before the provider's context: the provider
	 * frees the memory it made.  A retain of the device waits until
	 * both are done. */
	cuda_registry_release_allocations(&device->primary_state);
	if (provider_context != NULL && device->provider->mem != NULL)
		(void)device->provider->mem->context_destroy(provider_context);
	pthread_mutex_lock(&cuda_registry_lock);
	device->closing = 0;
	pthread_cond_broadcast(&cuda_registry_idle);
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}

/* ---- the contexts the caller created ------------------------------------- */

CUresult
cuda_registry_context_create(cuda_device *device, void *provider_context,
    CUcontext *context)
{
	cuda_context *entry;
	CUresult result;

	if (device == NULL || context == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	entry = calloc(1, sizeof(*entry));
	if (entry == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	entry->state.magic = CUDA_NATIVE_CONTEXT_MAGIC;
	entry->state.references = 1;
	entry->state.device = device;
	entry->state.provider_context = provider_context;
	pthread_mutex_lock(&cuda_registry_lock);
	entry->next = registry.created;
	registry.created = entry;
	/* Publish the handle only after the caller has a new stack frame.
	 * On failure cuCtxCreate still owns the provider context. */
	result = cuda_context_push_locked(&entry->state);
	if (result != CUDA_SUCCESS)
		registry.created = entry->next;
	pthread_mutex_unlock(&cuda_registry_lock);
	if (result != CUDA_SUCCESS) {
		free(entry);
		return (result);
	}
	*context = &entry->state;
	return (CUDA_SUCCESS);
}

static CUresult context_destroy_body(CUcontext context);

CUresult
cuda_registry_context_destroy(CUcontext context)
{
	CUresult result;
	int old;

	(void)pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
	result = context_destroy_body(context);
	(void)pthread_setcancelstate(old, &old);
	return (result);
}

static CUresult
context_destroy_body(CUcontext context)
{
	cuda_context **link, *entry = NULL;
	cuda_device *device;
	void *provider_context = NULL;

	if (context == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	pthread_mutex_lock(&cuda_registry_lock);
	for (link = &registry.created; *link != NULL; link = &(*link)->next)
		if (&(*link)->state == context) {
			entry = *link;
			*link = entry->next;
			break;
		}
	if (entry == NULL) {
		pthread_mutex_unlock(&cuda_registry_lock);
		return (CUDA_ERROR_INVALID_CONTEXT);
	}
	device = entry->state.device;
	provider_context = entry->state.provider_context;
	entry->state.provider_context = NULL;
	entry->state.magic = 0;
	entry->state.references = 0;
	cuda_context_unbind_locked(context);
	pthread_mutex_unlock(&cuda_registry_lock);
	/* The allocations go before the provider's context: the provider
	 * frees the memory it made. */
	cuda_registry_release_allocations(&entry->state);
	if (provider_context != NULL && device != NULL &&
	    device->provider->mem != NULL)
		(void)device->provider->mem->context_destroy(provider_context);
	free(entry);
	return (CUDA_SUCCESS);
}

/* The state of a context: the primary one of a device, or one the caller
 * created. */
static struct CUctx_st *
context_state(CUcontext context)
{
	cuda_context *created;
	unsigned i;

	if (context == NULL)
		return (NULL);
	pthread_mutex_lock(&cuda_registry_lock);
	for (created = registry.created; created != NULL; created = created->next)
		if (&created->state == context) {
			struct CUctx_st *state = &created->state;

			pthread_mutex_unlock(&cuda_registry_lock);
			return (state);
		}
	for (i = 0; i < registry.physical_count; i++)
		if (&registry.physical[i].primary_state == context) {
			struct CUctx_st *state = &registry.physical[i].primary_state;

			/* A primary context nobody holds is not a context. */
			if (state->magic != CUDA_NATIVE_CONTEXT_MAGIC ||
			    state->references == 0) {
				cuda_reason_set("the primary context is not "
				    "held: call cuDevicePrimaryCtxRetain");
				state = NULL;
			}
			pthread_mutex_unlock(&cuda_registry_lock);
			return (state);
		}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (NULL);
}

void *
cuda_registry_context_provider(CUcontext context)
{
	struct CUctx_st *state = context_state(context);

	return (state == NULL ? NULL : state->provider_context);
}

cuda_device *
cuda_registry_context_device(CUcontext context)
{
	struct CUctx_st *state = context_state(context);

	return (state == NULL ? NULL : state->device);
}
