/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The virtual memory management calls, the first half: the granularity,
 * the reservations of addresses and the physical memory.  cuda_vmm_map.c
 * holds the other half (the mappings between the two).  The shared code
 * owns the contract; the provider owns the address space and the memory
 * (cuda_vmm_internal.h).
 */
#include <stdio.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_mem_internal.h"
#include "cuda_vmm_internal.h"

pthread_mutex_t cuda_vmm_lock = PTHREAD_MUTEX_INITIALIZER;

static struct cuda_vmm_reservation *reservations_list;
static struct cuda_vmm_physical *physicals;
static CUmemGenericAllocationHandle next_handle = CUDA_VMM_HANDLE_FIRST;

CUresult
cuda_vmm_refuse(CUresult result, const char *reason)
{
	cuda_reason_set(reason);
	return (result);
}

#ifdef CUDA_NATIVE_TESTING
static int test_no_backend;

void
cuda_vmm_test_no_backend(int on)
{
	test_no_backend = on;
}
#endif

CUresult
cuda_vmm_enter(struct CUctx_st **context, const cuda_vmm_ops **ops)
{
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	*context = cuda_current_context();
	if (*context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	*ops = (*context)->device->provider->vmm;
#ifdef CUDA_NATIVE_TESTING
	if (test_no_backend)
		*ops = NULL;
#endif
	if (*ops == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_NOT_SUPPORTED, "the provider "
		    "of this device has no virtual memory backend; select a "
		    "provider that has one, for example CUDA_NATIVE_BACKEND=fake"));
	return (CUDA_SUCCESS);
}

/* The location of a memory request: the device of the current context. */
static CUresult
location_check(const struct CUctx_st *context, const CUmemLocation *location)
{
	if (location->type == CU_MEM_LOCATION_TYPE_INVALID ||
	    (unsigned)location->type > CU_MEM_LOCATION_TYPE_HOST_NUMA_CURRENT)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the memory "
		    "location type is not one of the CUmemLocationType values"));
	if (location->type != CU_MEM_LOCATION_TYPE_DEVICE)
		return (cuda_vmm_refuse(CUDA_ERROR_NOT_SUPPORTED, "only "
		    "memory on a device is implemented: the location type is "
		    "not CU_MEM_LOCATION_TYPE_DEVICE"));
	if (location->id < 0 || (unsigned)location->id >= cuda_registry_count())
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_DEVICE, "the "
		    "location names a device that does not exist"));
	if (location->id != cuda_registry_ordinal(context->device))
		return (cuda_vmm_refuse(CUDA_ERROR_NOT_SUPPORTED, "the memory "
		    "is made on the device of the current context: the "
		    "location names another device"));
	return (CUDA_SUCCESS);
}

CUresult
cuda_vmm_prop_check(const struct CUctx_st *context,
    const CUmemAllocationProp *prop)
{
	if (prop == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "allocation properties are null"));
	if (prop->type != CU_MEM_ALLOCATION_TYPE_PINNED)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "allocation type is not CU_MEM_ALLOCATION_TYPE_PINNED"));
	if (prop->requestedHandleTypes != CU_MEM_HANDLE_TYPE_NONE)
		return (cuda_vmm_refuse(CUDA_ERROR_NOT_SUPPORTED, "memory is "
		    "not shared with another process: the handle type must be "
		    "CU_MEM_HANDLE_TYPE_NONE"));
	if (prop->allocFlags.compressionType != 0 ||
	    prop->allocFlags.gpuDirectRDMACapable != 0 ||
	    prop->allocFlags.usage != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_NOT_SUPPORTED, "compression, "
		    "remote direct memory access and usage flags of an "
		    "allocation are not implemented: they must be zero"));
	return (location_check(context, &prop->location));
}

CUresult
cuda_vmm_minimum(const struct CUctx_st *context, const cuda_vmm_ops *ops,
    size_t *minimum)
{
	size_t recommended = 0;

	return (ops->granularity(context->provider_context, minimum,
	    &recommended));
}

CUresult
cuda_vmm_size_check(const struct CUctx_st *context, const cuda_vmm_ops *ops,
    size_t size, const char *what)
{
	size_t minimum = 0;
	CUresult result;

	result = cuda_vmm_minimum(context, ops, &minimum);
	if (result != CUDA_SUCCESS)
		return (result);
	if (size == 0 || size % minimum != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, what));
	return (CUDA_SUCCESS);
}

CUresult
cuMemGetAllocationGranularity(size_t *granularity,
    const CUmemAllocationProp *prop, CUmemAllocationGranularity_flags option)
{
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	size_t minimum = 0, recommended = 0;
	CUresult result;

	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (granularity == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "granularity output pointer is null"));
	if (option != CU_MEM_ALLOC_GRANULARITY_MINIMUM &&
	    option != CU_MEM_ALLOC_GRANULARITY_RECOMMENDED)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "granularity option is not CU_MEM_ALLOC_GRANULARITY_MINIMUM "
		    "or CU_MEM_ALLOC_GRANULARITY_RECOMMENDED"));
	result = cuda_vmm_prop_check(context, prop);
	if (result != CUDA_SUCCESS)
		return (result);
	result = ops->granularity(context->provider_context, &minimum,
	    &recommended);
	if (result != CUDA_SUCCESS)
		return (result);
	*granularity = option == CU_MEM_ALLOC_GRANULARITY_MINIMUM ? minimum :
	    recommended;
	return (CUDA_SUCCESS);
}

/* ---- the reservations of addresses --------------------------------------- */

/* Time: O(reservations); Space: O(1). */
struct cuda_vmm_reservation *
cuda_vmm_reservation_find(CUdeviceptr base, size_t bytes)
{
	struct cuda_vmm_reservation *entry;

	if (base + bytes < base)
		return (NULL);
	for (entry = reservations_list; entry != NULL; entry = entry->next)
		if (base >= entry->base &&
		    base - entry->base <= entry->bytes &&
		    bytes <= entry->bytes - (size_t)(base - entry->base))
			return (entry);
	return (NULL);
}

CUresult
cuMemAddressReserve(CUdeviceptr *ptr, size_t size, size_t alignment,
    CUdeviceptr addr, unsigned long long flags)
{
	struct cuda_vmm_reservation *entry;
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	size_t minimum = 0;
	uint64_t va = 0;
	void *provider = NULL;
	CUresult result;

	/* The address is a hint, and a hint the library does not follow is
	 * allowed: the range it reserves is the provider's choice. */
	(void)addr;
	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (ptr == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "address output pointer is null"));
	if (flags != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "reservation flags must be zero"));
	result = cuda_vmm_minimum(context, ops, &minimum);
	if (result != CUDA_SUCCESS)
		return (result);
	if (size == 0 || size % minimum != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the size of "
		    "a reservation is zero or not a whole number of the "
		    "granularity: ask cuMemGetAllocationGranularity"));
	if (alignment != 0 && (alignment & (alignment - 1)) != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "alignment is not zero or a power of two"));
	if (alignment < minimum)
		alignment = minimum;
	entry = calloc(1, sizeof(*entry));
	if (entry == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	result = ops->va_reserve(context->provider_context, size, alignment,
	    &va, &provider);
	if (result != CUDA_SUCCESS) {
		free(entry);
		return (result);
	}
	entry->base = (CUdeviceptr)va;
	entry->bytes = size;
	entry->context = context;
	entry->provider = provider;
	pthread_mutex_lock(&cuda_vmm_lock);
	entry->next = reservations_list;
	reservations_list = entry;
	pthread_mutex_unlock(&cuda_vmm_lock);
	*ptr = entry->base;
	return (CUDA_SUCCESS);
}

CUresult
cuMemAddressFree(CUdeviceptr ptr, size_t size)
{
	struct cuda_vmm_reservation **link, *entry = NULL;
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	CUresult result;

	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_vmm_lock);
	for (link = &reservations_list; *link != NULL; link = &(*link)->next)
		if ((*link)->base == ptr) {
			entry = *link;
			break;
		}
	if (entry == NULL)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "no "
		    "reservation starts at this address");
	else if (entry->bytes != size)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the size "
		    "is not the size of the reservation that starts at this "
		    "address");
	else if (entry->context != context)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_CONTEXT, "the "
		    "reservation belongs to another context");
	else if (entry->maps != NULL)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "memory is "
		    "still mapped in the reservation: cuMemUnmap it first");
	else
		*link = entry->next;
	pthread_mutex_unlock(&cuda_vmm_lock);
	if (result != CUDA_SUCCESS)
		return (result);
	(void)ops->va_release(entry->provider);
	free(entry);
	return (CUDA_SUCCESS);
}

/* ---- the physical memory ---------------------------------------------------- */

CUresult
cuMemCreate(CUmemGenericAllocationHandle *handle, size_t size,
    const CUmemAllocationProp *prop, unsigned long long flags)
{
	struct cuda_vmm_physical *entry;
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	void *object = NULL;
	CUresult result;

	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (handle == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the handle "
		    "output pointer is null"));
	if (flags != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "allocation flags must be zero"));
	result = cuda_vmm_prop_check(context, prop);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuda_vmm_size_check(context, ops, size, "the size of an "
	    "allocation is zero or not a whole number of the granularity: "
	    "ask cuMemGetAllocationGranularity");
	if (result != CUDA_SUCCESS)
		return (result);
	entry = calloc(1, sizeof(*entry));
	if (entry == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	result = ops->phys_create(context->provider_context, size, &object);
	if (result != CUDA_SUCCESS) {
		free(entry);
		return (result);
	}
	entry->handle_refs = 1;
	/* Keep the effective properties, excluding caller metadata and padding. */
	entry->prop.type = prop->type;
	entry->prop.location = prop->location;
	entry->prop.requestedHandleTypes = prop->requestedHandleTypes;
	entry->bytes = size;
	entry->context = context;
	entry->object = object;
	entry->refs = 1;
	pthread_mutex_lock(&cuda_vmm_lock);
	entry->handle = next_handle++;
	entry->next = physicals;
	physicals = entry;
	pthread_mutex_unlock(&cuda_vmm_lock);
	*handle = entry->handle;
	return (CUDA_SUCCESS);
}

/* Time: O(physical allocations); Space: O(1). */
struct cuda_vmm_physical *
cuda_vmm_physical_find(CUmemGenericAllocationHandle handle)
{
	struct cuda_vmm_physical *entry;

	for (entry = physicals; entry != NULL; entry = entry->next)
		if (entry->handle == handle && entry->handle_refs != 0)
			return (entry);
	return (NULL);
}

static void
physical_free(struct cuda_vmm_physical *entry)
{
	struct cuda_vmm_physical **link;

	for (link = &physicals; *link != NULL; link = &(*link)->next)
		if (*link == entry) {
			*link = entry->next;
			break;
		}
	(void)entry->context->device->provider->vmm->phys_release(
	    entry->object);
	free(entry);
}

void
cuda_vmm_physical_unref(struct cuda_vmm_physical *entry)
{
	if (--entry->refs == 0)
		physical_free(entry);
}

CUresult
cuMemRelease(CUmemGenericAllocationHandle handle)
{
	struct cuda_vmm_physical *entry;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_vmm_lock);
	entry = cuda_vmm_physical_find(handle);
	if (entry == NULL)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "no "
		    "physical allocation has this handle, or it was released");
	else {
		/* A later retain through a surviving mapping must not revive
		 * an expired handle. Reserve a fresh name under the VMM lock. */
		if (--entry->handle_refs == 0 && entry->refs > 1)
			entry->handle = next_handle++;
		cuda_vmm_physical_unref(entry);
	}
	pthread_mutex_unlock(&cuda_vmm_lock);
	return (result);
}

/* ---- the mappings go ------------------------------------------------------------ */

/* A provider that refuses the unmap still has the range mapped: the mapping
 * stays as it is, in its reservation, and the result says so. */
CUresult
cuda_vmm_discard_locked(cuda_allocation *entry)
{
	struct cuda_vmm_mapping *mapping = entry->vmm;
	struct cuda_vmm_mapping **link;
	struct cuda_vmm_reservation *reservation = mapping->reservation;
	CUresult result;

	result = entry->context->device->provider->vmm->unmap(
	    mapping->provider);
	if (result != CUDA_SUCCESS)
		return (result);
	for (link = &reservation->maps; *link != NULL; link = &(*link)->next)
		if (*link == mapping) {
			*link = mapping->next;
			break;
		}
	cuda_vmm_physical_unref(mapping->physical);
	entry->vmm = NULL;
	free(mapping);
	return (CUDA_SUCCESS);
}

/* The teardown of a context has nobody to tell: a mapping the provider
 * cannot unmap is left where it is. */
void
cuda_vmm_discard(cuda_allocation *entry)
{
	pthread_mutex_lock(&cuda_vmm_lock);
	(void)cuda_vmm_discard_locked(entry);
	pthread_mutex_unlock(&cuda_vmm_lock);
}

unsigned
cuda_vmm_access_get(const cuda_allocation *entry)
{
	if (entry->vmm == NULL)
		return (CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	return (__atomic_load_n(&entry->vmm->access, __ATOMIC_ACQUIRE));
}

int
cuda_vmm_access_ok(const cuda_allocation *entry, int write)
{
	unsigned access;

	if (entry->vmm == NULL)
		return (1);
	access = cuda_vmm_access_get(entry);
	if (write)
		return ((access & CUDA_VMM_ACCESS_WRITE) != 0);
	return (access != CU_MEM_ACCESS_FLAGS_PROT_NONE);
}

/* The context goes: the mappings are gone already (they are allocations of
 * the context); what is left is the memory nobody released and the ranges
 * nobody freed. */
/* The room for the reason that names a range that stays mapped. */
#define VMM_REASON_BYTES	160

/* A mapping the provider refused to unmap while the context went is still
 * on its range: ask once more before the memory and the range go, and name
 * what stays mapped.  The caller holds the lock.  Time: O(mappings);
 * Space: O(1). */
static void
vmm_unmap_left(struct CUctx_st *context)
{
	struct cuda_vmm_reservation *reservation;
	struct cuda_vmm_mapping **link, *left;
	char text[VMM_REASON_BYTES];

	for (reservation = reservations_list; reservation != NULL;
	    reservation = reservation->next) {
		if (reservation->context != context)
			continue;
		link = &reservation->maps;
		while ((left = *link) != NULL) {
			if (context->device->provider->vmm->unmap(
			    left->provider) == CUDA_SUCCESS) {
				*link = left->next;
				free(left);
				continue;
			}
			(void)snprintf(text, sizeof(text), "the provider did not "
			    "unmap the range at 0x%llx (%zu bytes) when its "
			    "context went: it still has it mapped",
			    (unsigned long long)left->base, left->bytes);
			cuda_reason_set(text);
			link = &left->next;
		}
	}
}

void
cuda_vmm_drop_context(struct CUctx_st *context)
{
	struct cuda_vmm_reservation **rlink, *reservation;
	struct cuda_vmm_physical **plink, *physical;

	pthread_mutex_lock(&cuda_vmm_lock);
	vmm_unmap_left(context);
	plink = &physicals;
	while ((physical = *plink) != NULL) {
		if (physical->context != context) {
			plink = &physical->next;
			continue;
		}
		*plink = physical->next;
		(void)context->device->provider->vmm->phys_release(
		    physical->object);
		free(physical);
	}
	rlink = &reservations_list;
	while ((reservation = *rlink) != NULL) {
		if (reservation->context != context) {
			rlink = &reservation->next;
			continue;
		}
		*rlink = reservation->next;
		(void)context->device->provider->vmm->va_release(
		    reservation->provider);
		/* A mapping the provider refused to unmap at the teardown is
		 * still on the range: its record goes with the range. */
		while (reservation->maps != NULL) {
			struct cuda_vmm_mapping *left = reservation->maps;

			reservation->maps = left->next;
			free(left);
		}
		free(reservation);
	}
	pthread_mutex_unlock(&cuda_vmm_lock);
}

#ifdef CUDA_NATIVE_TESTING
void
cuda_vmm_test_counts(unsigned *reservations, unsigned *physical,
    unsigned *mappings)
{
	struct cuda_vmm_reservation *reservation;
	struct cuda_vmm_physical *entry;
	struct cuda_vmm_mapping *mapping;

	*reservations = *physical = *mappings = 0;
	pthread_mutex_lock(&cuda_vmm_lock);
	for (reservation = reservations_list; reservation != NULL;
	    reservation = reservation->next) {
		(*reservations)++;
		for (mapping = reservation->maps; mapping != NULL;
		    mapping = mapping->next)
			(*mappings)++;
	}
	for (entry = physicals; entry != NULL; entry = entry->next)
		(*physical)++;
	pthread_mutex_unlock(&cuda_vmm_lock);
}
#endif
