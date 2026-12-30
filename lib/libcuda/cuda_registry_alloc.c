/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registry, the allocations: the allocations of every context, the calls
 * that use them, and the free of one with the provider it came from.
 */
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_array_internal.h"
#include "cuda_pointer_internal.h"
#include "cuda_registry_internal.h"
#include "cuda_vmm_internal.h"

/* A taken allocation is done with: the entry goes, and the teardown of its
 * context may go on.  Nothing of the context is touched after the lock is
 * let go. */
void
cuda_registry_finish(cuda_allocation *entry)
{
	struct CUctx_st *context = entry->context;

	free(entry);
	pthread_mutex_lock(&cuda_registry_lock);
	if (--context->pending == 0)
		pthread_cond_broadcast(&cuda_registry_idle);
	pthread_mutex_unlock(&cuda_registry_lock);
}

/* A taken allocation that is not done with: it goes back in the registry as
 * it was, and the teardown of its context may go on. */
void
cuda_registry_restore(cuda_allocation *entry)
{
	struct CUctx_st *context = entry->context;

	pthread_mutex_lock(&cuda_registry_lock);
	entry->next = registry.allocations;
	registry.allocations = entry;
	if (--context->pending == 0)
		pthread_cond_broadcast(&cuda_registry_idle);
	pthread_mutex_unlock(&cuda_registry_lock);
}

/* Free one allocation with the provider it came from.  The provider's
 * context is still alive when this runs.  A mapping of the virtual memory
 * calls is unmapped, not freed: the memory is the memory of its handle. */
void
cuda_registry_free_allocation(cuda_allocation *entry)
{
	const cuda_mem_ops *ops;

	if (entry->vmm != NULL) {
		cuda_vmm_discard(entry);
		cuda_registry_finish(entry);
		return;
	}
	/* Registered memory is the caller's own: nothing of it is freed. */
	if (entry->registered) {
		cuda_registry_finish(entry);
		return;
	}
	ops = entry->context->device->provider->mem;
	if (ops != NULL) {
		if (entry->host)
			(void)ops->host_free(entry->object);
		else
			(void)ops->device_free(entry->object);
	}
	cuda_registry_finish(entry);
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
	cuda_array_drop_context(context);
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
	/* What the virtual memory calls left: memory nobody released and
	 * ranges nobody freed. */
	cuda_vmm_drop_context(context);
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

/* Put an allocation the caller made (a mapping) in the registry. */
void
cuda_registry_insert(cuda_allocation *entry)
{
	pthread_mutex_lock(&cuda_registry_lock);
	entry->next = registry.allocations;
	registry.allocations = entry;
	pthread_mutex_unlock(&cuda_registry_lock);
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
	bool foreign = false;

	/* Independent address spaces can contain the same numeric VA. */
	pthread_mutex_lock(&cuda_registry_lock);
	for (entry = registry.allocations; entry != NULL; entry = entry->next) {
		if (entry->registered || pointer < entry->device_ptr ||
		    (uint64_t)(pointer - entry->device_ptr) >= entry->bytes)
			continue;
		if (entry->context == context)
			break;
		foreign = true;
	}
	if (entry == NULL && foreign) {
		cuda_reason_set("the allocation belongs to another context");
		*result = CUDA_ERROR_INVALID_CONTEXT;
	} else if (entry == NULL) {
		cuda_reason_set("no allocation of this context holds this "
		    "device address");
		*result = CUDA_ERROR_INVALID_VALUE;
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

/* Put registered host memory in the registry, unless it overlaps host
 * memory the registry holds (registered or made by cuMemHostAlloc): the
 * check and the insert are one step, so two threads that register one range
 * get one success.  Time: O(allocations). */
CUresult
cuda_registry_insert_registered(cuda_allocation *entry)
{
	const cuda_allocation *other;
	uintptr_t at = (uintptr_t)entry->host_address, base;
	int overlap = 0;

	pthread_mutex_lock(&cuda_registry_lock);
	for (other = registry.allocations; other != NULL && !overlap;
	    other = other->next) {
		base = (uintptr_t)other->host_address;
		overlap = other->host && at < base + other->bytes &&
		    base < at + entry->bytes;
	}
	if (!overlap) {
		entry->next = registry.allocations;
		registry.allocations = entry;
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (overlap ? CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED :
	    CUDA_SUCCESS);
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
enum take_kind { TAKE_DEVICE, TAKE_HOST, TAKE_MAPPING, TAKE_REGISTERED };

/* Why an allocation that was found is not the kind the caller means, or
 * null when it is: the reason is set and the result is the one to return. */
static const char *
take_mismatch(const cuda_allocation *entry, enum take_kind kind,
    CUresult *result)
{
	*result = CUDA_ERROR_INVALID_VALUE;
	if (kind == TAKE_HOST && entry->registered)
		return ("the memory is registered host memory, not memory of "
		    "cuMemHostAlloc: cuMemHostUnregister ends it");
	if (kind == TAKE_REGISTERED && !entry->registered) {
		*result = CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED;
		return ("the host memory was made by cuMemHostAlloc, not "
		    "registered: cuMemFreeHost frees it");
	}
	if (kind == TAKE_DEVICE && entry->module_owned)
		return ("the memory is a global of a module: the module "
		    "frees it");
	if (kind == TAKE_DEVICE && entry->vmm != NULL)
		return ("the memory is a mapping of cuMemMap: cuMemUnmap ends "
		    "it");
	if (kind == TAKE_MAPPING && entry->vmm == NULL)
		return ("the memory is not a mapping of cuMemMap");
	return (NULL);
}

static cuda_allocation *
take_checked(CUdeviceptr device_ptr, void *host_address, enum take_kind kind,
    struct CUctx_st *context, CUresult *result)
{
	cuda_allocation **link, *entry = NULL;
	const char *mismatch = NULL;
	int by_host = kind == TAKE_HOST || kind == TAKE_REGISTERED;

	pthread_mutex_lock(&cuda_registry_lock);
	for (link = &registry.allocations; *link != NULL; link = &(*link)->next)
		if (by_host ? ((*link)->host &&
		    (*link)->host_address == host_address) :
		    (!(*link)->registered && (*link)->device_ptr == device_ptr)) {
			entry = *link;
			break;
		}
	if (entry == NULL) {
		cuda_reason_set(by_host ? "no host allocation of this "
		    "context has this address" : "no allocation of this "
		    "context has this address");
		*result = kind == TAKE_REGISTERED ?
		    CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED :
		    CUDA_ERROR_INVALID_VALUE;
		pthread_mutex_unlock(&cuda_registry_lock);
		return (NULL);
	}
	mismatch = take_mismatch(entry, kind, result);
	/* pinned memory made PORTABLE is the caller's in every context */
	if (mismatch == NULL && entry->context != context &&
	    !(kind == TAKE_HOST &&
	    (entry->host_flags & CU_MEMHOSTALLOC_PORTABLE) != 0)) {
		mismatch = "the allocation belongs to another context";
		*result = CUDA_ERROR_INVALID_CONTEXT;
	}
	if (mismatch != NULL) {
		cuda_reason_set(mismatch);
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
	return (take_checked(device_ptr, NULL, TAKE_DEVICE, context, result));
}

cuda_allocation *
cuda_registry_take_mapping(CUdeviceptr device_ptr, struct CUctx_st *context,
    CUresult *result)
{
	return (take_checked(device_ptr, NULL, TAKE_MAPPING, context, result));
}

cuda_allocation *
cuda_registry_take_registered(void *address, struct CUctx_st *context,
    CUresult *result)
{
	return (take_checked(0, address, TAKE_REGISTERED, context, result));
}

cuda_allocation *
cuda_registry_take_host_for(void *address, struct CUctx_st *context,
    CUresult *result)
{
	return (take_checked(0, address, TAKE_HOST, context, result));
}

cuda_allocation *
cuda_registry_take(CUdeviceptr device_ptr)
{
	cuda_allocation **link, *entry = NULL;

	pthread_mutex_lock(&cuda_registry_lock);
	for (link = &registry.allocations; *link != NULL; link = &(*link)->next)
		if (!(*link)->registered && (*link)->device_ptr == device_ptr) {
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

/* ---- what the registry tells about a pointer ------------------------------ */

static void
describe_fill(const cuda_allocation *entry, int by_host_address,
    cuda_pointer_info *info)
{
	info->context = entry->context;
	info->ordinal = cuda_registry_ordinal(entry->context->device);
	info->host = entry->host;
	info->sync_memops = entry->sync_memops;
	info->by_host_address = by_host_address;
	info->bytes = entry->bytes;
	info->device_base = entry->registered ? 0 : entry->device_ptr;
	info->host_base = (uint64_t)(uintptr_t)entry->host_address;
	info->base = by_host_address ? info->host_base : entry->device_ptr;
	/* Registered memory is not mapped for the device: it has no access. */
	info->device_mapped = !entry->registered;
	info->access = entry->registered ? CU_MEM_ACCESS_FLAGS_PROT_NONE :
	    cuda_vmm_access_get(entry);
}

/* A unique device address needs no current context. When private
 * address spaces overlap, only the current owner can disambiguate. */
static cuda_allocation *
device_at_locked(uint64_t address)
{
	CUcontext current = cuda_current_context_locked();
	cuda_allocation *match = NULL;
	bool ambiguous = false;

	for (cuda_allocation *entry = registry.allocations; entry != NULL;
	    entry = entry->next) {
		if (entry->registered || address < entry->device_ptr ||
		    address - entry->device_ptr >= entry->bytes)
			continue;
		if (entry->context == current)
			return (entry);
		if (match == NULL)
			match = entry;
		else
			ambiguous = true;
	}
	return (ambiguous ? NULL : match);
}

int
cuda_registry_describe(uint64_t address, cuda_pointer_info *info)
{
	const cuda_allocation *entry;
	int found;

	pthread_mutex_lock(&cuda_registry_lock);
	entry = device_at_locked(address);
	found = entry != NULL;
	if (found)
		describe_fill(entry, 0, info);
	for (entry = registry.allocations; entry != NULL && !found;
	    entry = entry->next)
		if (entry->host && address >= (uintptr_t)entry->host_address &&
		    address - (uintptr_t)entry->host_address < entry->bytes) {
			describe_fill(entry, 1, info);
			found = 1;
		}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (found);
}

/* The policy belongs to the whole device allocation. All provider
 * transfers already complete before returning to the caller. */
CUresult
cuda_registry_sync_memops(CUdeviceptr address, int enabled)
{
	cuda_allocation *entry;
	CUresult result = CUDA_ERROR_INVALID_VALUE;

	pthread_mutex_lock(&cuda_registry_lock);
	entry = device_at_locked(address);
	if (entry != NULL) {
		entry->sync_memops = enabled;
		result = CUDA_SUCCESS;
	}
	pthread_mutex_unlock(&cuda_registry_lock);
	return (result);
}
