/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registry, the allocations: the allocations of every context, the calls
 * that use them, and the free of one with the provider it came from.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_registry_internal.h"

/* Free one allocation with the provider it came from.  The provider's
 * context is still alive when this runs. */
void
cuda_registry_free_allocation(cuda_allocation *entry)
{
	cuda_device *device;
	const cuda_mem_ops *ops;

	struct CUctx_st *context = entry->context;

	device = context->device;
	ops = device->provider->mem;
	if (ops != NULL) {
		if (entry->host)
			(void)ops->host_free(entry->object);
		else
			(void)ops->device_free(entry->object);
	}
	free(entry);
	/* The free is done: the context may go.  Nothing of it is touched
	 * after the lock is let go. */
	pthread_mutex_lock(&cuda_registry_lock);
	if (--context->pending == 0)
		pthread_cond_broadcast(&cuda_registry_idle);
	pthread_mutex_unlock(&cuda_registry_lock);
}

static void allocation_wait_idle(cuda_allocation *entry);

/* Take the allocations of a context out of the registry.  The caller frees
 * them with the provider, outside the lock. */
static cuda_allocation *
take_allocations(struct CUctx_st *context)
{
	cuda_allocation **link, *entry, *taken = NULL;

	pthread_mutex_lock(&cuda_registry_lock);
	link = &registry.allocations;
	while ((entry = *link) != NULL) {
		if (entry->context != context) {
			link = &entry->next;
			continue;
		}
		*link = entry->next;
		entry->next = taken;
		taken = entry;
		context->pending++;
	}
	/* The calls that use them finish first. */
	for (entry = taken; entry != NULL; entry = entry->next)
		allocation_wait_idle(entry);
	pthread_mutex_unlock(&cuda_registry_lock);
	return (taken);
}

/* Free every allocation of a context that is going away. */
void
cuda_registry_release_allocations(struct CUctx_st *context)
{
	cuda_allocation *entry, *next;

	/* The streams and events go first: nothing queued on them may
	 * outlive the context.  The modules go next: they hold the globals'
	 * allocations. */
	cuda_sync_drop_context(context);
	cuda_module_drop_context(context);
	entry = take_allocations(context);
	while (entry != NULL) {
		next = entry->next;
		cuda_registry_free_allocation(entry);
		entry = next;
	}
	/* The frees that other threads took out of the registry earlier are
	 * done too before the provider's context goes. */
	pthread_mutex_lock(&cuda_registry_lock);
	while (context->pending != 0)
		cuda_registry_wait_nocancel(&cuda_registry_idle, &cuda_registry_lock);
	pthread_mutex_unlock(&cuda_registry_lock);
}
/* ---- the allocations -------------------------------------------------------- */

CUresult
cuda_registry_allocate(struct CUctx_st *context, int host, size_t bytes,
    cuda_allocation **allocation)
{
	const cuda_mem_ops *ops;
	cuda_allocation *entry;
	void *object = NULL, *host_address = NULL;
	uint64_t device_ptr = 0;
	CUresult result;

	if (context == NULL || allocation == NULL || context->device == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	ops = context->device->provider->mem;
	if (ops == NULL) {
		cuda_reason_set("the provider of this device has no memory "
		    "backend");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	entry = calloc(1, sizeof(*entry));
	if (entry == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	if (host)
		result = ops->host_alloc(context->provider_context, bytes,
		    &object, &host_address, &device_ptr);
	else
		result = ops->device_alloc(context->provider_context, bytes,
		    &object, &device_ptr);
	if (result != CUDA_SUCCESS) {
		free(entry);
		return (result);
	}
	entry->device_ptr = (CUdeviceptr)device_ptr;
	entry->object = object;
	entry->host_address = host_address;
	entry->bytes = bytes;
	entry->host = host;
	entry->context = context;
	pthread_mutex_lock(&cuda_registry_lock);
	entry->next = registry.allocations;
	registry.allocations = entry;
	pthread_mutex_unlock(&cuda_registry_lock);
	*allocation = entry;
	return (CUDA_SUCCESS);
}

/* Wait, under cuda_registry_lock, until no call uses an allocation that is out of
 * the list: nobody can start a call on it any more. */
static void
allocation_wait_idle(cuda_allocation *entry)
{
	while (entry->busy != 0)
		cuda_registry_wait_nocancel(&cuda_registry_idle, &cuda_registry_lock);
}

/* The allocation whose range holds a device address, used by one call: the
 * free of it waits for the call.  Refused: no allocation holds the address
 * (a pointer already freed too), or it belongs to another context. */
cuda_allocation *
cuda_registry_acquire_at(CUdeviceptr pointer, struct CUctx_st *context,
    CUresult *result)
{
	cuda_allocation *entry;

	pthread_mutex_lock(&cuda_registry_lock);
	for (entry = registry.allocations; entry != NULL; entry = entry->next)
		if (pointer >= entry->device_ptr &&
		    (uint64_t)(pointer - entry->device_ptr) < entry->bytes)
			break;
	if (entry == NULL) {
		cuda_reason_set("no allocation of this context holds this "
		    "device address");
		*result = CUDA_ERROR_INVALID_VALUE;
	} else if (entry->context != context) {
		cuda_reason_set("the allocation belongs to another context");
		*result = CUDA_ERROR_INVALID_CONTEXT;
		entry = NULL;
	} else {
		entry->busy++;
		*result = CUDA_SUCCESS;
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (entry);
}

/* The registered host allocation that holds a range, used by one call. */
cuda_allocation *
cuda_registry_acquire_host(const void *address, size_t bytes)
{
	cuda_allocation *entry;
	uintptr_t at = (uintptr_t)address;

	pthread_mutex_lock(&cuda_registry_lock);
	for (entry = registry.allocations; entry != NULL; entry = entry->next) {
		uintptr_t base = (uintptr_t)entry->host_address;

		if (entry->host && at >= base && at - base < entry->bytes &&
		    bytes <= entry->bytes - (at - base)) {
			entry->busy++;
			break;
		}
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (entry);
}

void
cuda_registry_release(cuda_allocation *entry)
{
	pthread_mutex_lock(&cuda_registry_lock);
	if (--entry->busy == 0)
		pthread_cond_broadcast(&cuda_registry_idle);
	pthread_mutex_unlock(&cuda_registry_lock);
}

/* The free of an allocation: the lookup, the checks and the removal are one
 * step under the lock.  A second free of the same pointer finds nothing. */
static cuda_allocation *
take_checked(CUdeviceptr device_ptr, void *host_address, int by_host,
    struct CUctx_st *context, CUresult *result)
{
	cuda_allocation **link, *entry = NULL;

	pthread_mutex_lock(&cuda_registry_lock);
	for (link = &registry.allocations; *link != NULL; link = &(*link)->next)
		if (by_host ? ((*link)->host &&
		    (*link)->host_address == host_address) :
		    (*link)->device_ptr == device_ptr) {
			entry = *link;
			break;
		}
	if (entry == NULL) {
		cuda_reason_set(by_host ? "no host allocation of this "
		    "context has this address" : "no allocation of this "
		    "context has this address");
		*result = CUDA_ERROR_INVALID_VALUE;
	} else if (!by_host && entry->module_owned) {
		cuda_reason_set("the memory is a global of a module: the "
		    "module frees it");
		*result = CUDA_ERROR_INVALID_VALUE;
		entry = NULL;
	} else if (entry->context != context) {
		cuda_reason_set("the allocation belongs to another context");
		*result = CUDA_ERROR_INVALID_CONTEXT;
		entry = NULL;
	} else {
		*link = entry->next;
		entry->next = NULL;
		entry->context->pending++;
		allocation_wait_idle(entry);
		*result = CUDA_SUCCESS;
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (entry);
}

cuda_allocation *
cuda_registry_take_for(CUdeviceptr device_ptr, struct CUctx_st *context,
    CUresult *result)
{
	return (take_checked(device_ptr, NULL, 0, context, result));
}

cuda_allocation *
cuda_registry_take_host_for(void *address, struct CUctx_st *context,
    CUresult *result)
{
	return (take_checked(0, address, 1, context, result));
}

cuda_allocation *
cuda_registry_take(CUdeviceptr device_ptr)
{
	cuda_allocation **link, *entry = NULL;

	pthread_mutex_lock(&cuda_registry_lock);
	for (link = &registry.allocations; *link != NULL; link = &(*link)->next)
		if ((*link)->device_ptr == device_ptr) {
			entry = *link;
			*link = entry->next;
			entry->next = NULL;
			entry->context->pending++;
			allocation_wait_idle(entry);
			break;
		}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (entry);
}
