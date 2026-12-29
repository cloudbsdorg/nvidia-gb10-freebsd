/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The virtual memory management calls, the second half: the mappings
 * between a range of addresses and physical memory, and the access to them.
 * A mapping is an allocation of the registry, so a copy, a fill and a query
 * about a pointer reach it by its address.  The calls that work on a range
 * (cuMemUnmap, cuMemSetAccess) take whole mappings: a range that starts or
 * ends inside one is refused.
 */
#include <limits.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_vmm_internal.h"

/* A mapping starts and ends on the granularity of the provider, in the
 * address, in the size and in the offset into the memory. */
static CUresult
map_alignment_check(const struct CUctx_st *context, const cuda_vmm_ops *ops,
    CUdeviceptr ptr, size_t size, size_t offset)
{
	size_t minimum = 0;
	CUresult result;

	result = cuda_vmm_minimum(context, ops, &minimum);
	if (result != CUDA_SUCCESS)
		return (result);
	if (size == 0 || size % minimum != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the size of "
		    "a mapping is zero or not a whole number of the "
		    "granularity: ask cuMemGetAllocationGranularity"));
	if (ptr % minimum != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the address "
		    "of a mapping is not a whole number of the granularity: "
		    "ask cuMemGetAllocationGranularity"));
	if (offset % minimum != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the offset "
		    "of a mapping is not a whole number of the granularity: "
		    "ask cuMemGetAllocationGranularity"));
	return (CUDA_SUCCESS);
}

/* A new mapping in a reservation, in the order of the addresses, and as an
 * allocation of the registry.  The memory of the object is the memory of the
 * mapping, from offset on.  The lock is held. */
static CUresult
mapping_add(struct cuda_vmm_reservation *reservation,
    struct cuda_vmm_physical *physical, CUdeviceptr ptr, size_t size,
    uint64_t offset, void *provider)
{
	struct cuda_vmm_mapping *mapping, **link;
	cuda_allocation *entry;

	mapping = calloc(1, sizeof(*mapping));
	entry = calloc(1, sizeof(*entry));
	if (mapping == NULL || entry == NULL) {
		free(mapping);
		free(entry);
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	mapping->base = ptr;
	mapping->bytes = size;
	mapping->offset = offset;
	mapping->reservation = reservation;
	mapping->physical = physical;
	mapping->provider = provider;
	mapping->access = CU_MEM_ACCESS_FLAGS_PROT_NONE;
	physical->refs++;
	for (link = &reservation->maps; *link != NULL &&
	    (*link)->base < ptr; link = &(*link)->next)
		;
	mapping->next = *link;
	*link = mapping;
	entry->device_ptr = ptr;
	entry->object = physical->object;
	entry->bytes = size;
	entry->object_offset = offset;
	entry->context = reservation->context;
	entry->vmm = mapping;
	cuda_registry_insert(entry);
	return (CUDA_SUCCESS);
}

CUresult
cuMemMap(CUdeviceptr ptr, size_t size, size_t offset,
    CUmemGenericAllocationHandle handle, unsigned long long flags)
{
	struct cuda_vmm_reservation *reservation;
	struct cuda_vmm_physical *physical;
	struct cuda_vmm_mapping *other;
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	void *provider = NULL;
	CUresult result;

	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (flags != 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the mapping "
		    "flags must be zero"));
	result = map_alignment_check(context, ops, ptr, size, offset);
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_vmm_lock);
	reservation = cuda_vmm_reservation_find(ptr, size);
	physical = cuda_vmm_physical_find(handle);
	if (reservation == NULL)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the range "
		    "is not inside a reservation of addresses");
	else if (physical == NULL)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "no "
		    "physical allocation has this handle, or it was released");
	else if (reservation->context != context ||
	    physical->context != context)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_CONTEXT, "the "
		    "reservation or the memory belongs to another context");
	else if (offset > physical->bytes || size > physical->bytes - offset)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the offset "
		    "and the size run past the end of the memory");
	if (result == CUDA_SUCCESS)
		for (other = reservation->maps; other != NULL;
		    other = other->next)
			if (other->base < ptr + size &&
			    ptr < other->base + other->bytes) {
				result = cuda_vmm_refuse(CUDA_ERROR_ALREADY_MAPPED,
				    "part of the range is mapped already");
				break;
			}
	if (result == CUDA_SUCCESS && physical->refs == UINT_MAX)
		result = cuda_vmm_refuse(CUDA_ERROR_OUT_OF_MEMORY,
		    "the physical allocation reference count is full");
	if (result == CUDA_SUCCESS)
		result = ops->map(reservation->provider, ptr, physical->object,
		    offset, size, &provider);
	if (result == CUDA_SUCCESS) {
		result = mapping_add(reservation, physical, ptr, size, offset,
		    provider);
		if (result != CUDA_SUCCESS)
			(void)ops->unmap(provider);
	}
	pthread_mutex_unlock(&cuda_vmm_lock);
	return (result);
}

/* The mappings that fill [ptr, ptr + size) exactly: the first of them and
 * how many there are.  A range with no mapping is not mapped; a range that
 * starts or ends inside a mapping, or has a hole, is an invalid value.  The
 * lock is held. */
static CUresult
range_collect(const struct cuda_vmm_reservation *reservation, CUdeviceptr ptr,
    size_t size, struct cuda_vmm_mapping **first, unsigned *count)
{
	const char *refusal = "the range starts or ends inside a mapping, or "
	    "holds an address that is not mapped";
	struct cuda_vmm_mapping *mapping;
	CUdeviceptr cursor = ptr, end = ptr + size;

	*first = NULL;
	*count = 0;
	for (mapping = reservation->maps; mapping != NULL;
	    mapping = mapping->next) {
		if (mapping->base + mapping->bytes <= ptr)
			continue;
		if (mapping->base >= end)
			break;
		if (mapping->base != cursor ||
		    mapping->base + mapping->bytes > end)
			return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE,
			    refusal));
		if (*first == NULL)
			*first = mapping;
		cursor = mapping->base + mapping->bytes;
		(*count)++;
	}
	if (*count == 0)
		return (cuda_vmm_refuse(CUDA_ERROR_NOT_MAPPED, "no memory is "
		    "mapped in the range"));
	if (cursor != end)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, refusal));
	return (CUDA_SUCCESS);
}

/* The reservation of a range of the calling thread's context, with the
 * mappings that fill it; the lock is held. */
static CUresult
range_find(struct CUctx_st *context, CUdeviceptr ptr, size_t size,
    struct cuda_vmm_reservation **reservation,
    struct cuda_vmm_mapping **first, unsigned *count)
{
	if (size == 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the size "
		    "of the range is zero"));
	*reservation = cuda_vmm_reservation_find(ptr, size);
	if (*reservation == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the range "
		    "is not inside a reservation of addresses"));
	if ((*reservation)->context != context)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_CONTEXT, "the "
		    "reservation belongs to another context"));
	return (range_collect(*reservation, ptr, size, first, count));
}

CUresult
cuMemUnmap(CUdeviceptr ptr, size_t size)
{
	struct cuda_vmm_reservation *reservation;
	struct cuda_vmm_mapping *first = NULL, *mapping;
	cuda_allocation *taken = NULL, *kept = NULL, *entry, *next;
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	unsigned count = 0, i;
	CUresult result, status;

	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_vmm_lock);
	result = range_find(context, ptr, size, &reservation, &first, &count);
	/* The mappings leave the registry first, after the calls that use
	 * them: nobody finds the memory while it is being unmapped. */
	for (mapping = first, i = 0; result == CUDA_SUCCESS && i < count;
	    i++, mapping = mapping->next) {
		entry = cuda_registry_take_mapping(mapping->base, context,
		    &result);
		if (entry == NULL)
			break;
		entry->next = taken;
		taken = entry;
	}
	/* A mapping the provider cannot unmap goes back in the registry as
	 * it was, and the call says so; the others are gone. */
	for (entry = taken, taken = NULL; entry != NULL; entry = next) {
		next = entry->next;
		status = cuda_vmm_discard_locked(entry);
		if (status == CUDA_SUCCESS) {
			entry->next = taken;
			taken = entry;
			continue;
		}
		entry->next = kept;
		kept = entry;
		if (result == CUDA_SUCCESS)
			result = status;
	}
	pthread_mutex_unlock(&cuda_vmm_lock);
	while (taken != NULL) {
		entry = taken;
		taken = entry->next;
		cuda_registry_finish(entry);
	}
	while (kept != NULL) {
		entry = kept;
		kept = entry->next;
		cuda_registry_restore(entry);
	}
	return (result);
}

/* The access a descriptor list gives the device of the context: the last
 * descriptor wins.  Another device, and flags that are not an access, are
 * refused. */
static CUresult
access_parse(const struct CUctx_st *context, const CUmemAccessDesc *desc,
    size_t count, unsigned *access)
{
	size_t i;

	if (desc == NULL || count == 0)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the access "
		    "descriptors are null or none"));
	for (i = 0; i < count; i++) {
		if (desc[i].location.type != CU_MEM_LOCATION_TYPE_DEVICE)
			return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
			    "location of an access is not a device"));
		if (desc[i].location.id != cuda_registry_ordinal(context->device))
			return (cuda_vmm_refuse(CUDA_ERROR_NOT_SUPPORTED,
			    "access is given to the device of the current "
			    "context only: peer access is not implemented"));
		if (desc[i].flags != CU_MEM_ACCESS_FLAGS_PROT_NONE &&
		    desc[i].flags != CU_MEM_ACCESS_FLAGS_PROT_READ &&
		    desc[i].flags != CU_MEM_ACCESS_FLAGS_PROT_READWRITE)
			return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE, "the "
			    "access flags are not none, read, or read and "
			    "write"));
		*access = (unsigned)desc[i].flags;
	}
	return (CUDA_SUCCESS);
}

/* Give the mappings the access, one by one; a failure puts the ones done
 * and the one that failed back as they were, and the access the mappings report changes only when
 * every one of them took it. */
static CUresult
access_apply(const cuda_vmm_ops *ops, struct cuda_vmm_mapping *first,
    unsigned count, unsigned access)
{
	struct cuda_vmm_mapping *mapping = first, *undo;
	unsigned i;
	CUresult result = CUDA_SUCCESS;

	for (i = 0; i < count && result == CUDA_SUCCESS; i++) {
		result = ops->protect(mapping->provider, access);
		if (result == CUDA_SUCCESS) {
			mapping = mapping->next;
			continue;
		}
		for (undo = first; undo != mapping->next; undo = undo->next)
			if (ops->protect(undo->provider, undo->access) !=
			    CUDA_SUCCESS) {
				/* The tables could not be put back: the
				 * provider is asked to give the device no
				 * access, and the mapping says so, whatever
				 * the provider answers. */
				(void)ops->protect(undo->provider,
				    CU_MEM_ACCESS_FLAGS_PROT_NONE);
				__atomic_store_n(&undo->access,
				    CU_MEM_ACCESS_FLAGS_PROT_NONE,
				    __ATOMIC_RELEASE);
			}
	}
	if (result != CUDA_SUCCESS)
		return (result);
	for (mapping = first, i = 0; i < count; i++, mapping = mapping->next)
		__atomic_store_n(&mapping->access, access, __ATOMIC_RELEASE);
	return (CUDA_SUCCESS);
}

CUresult
cuMemSetAccess(CUdeviceptr ptr, size_t size, const CUmemAccessDesc *desc,
    size_t count)
{
	struct cuda_vmm_reservation *reservation;
	struct cuda_vmm_mapping *first = NULL;
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	unsigned mappings = 0, access = 0;
	CUresult result;

	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	result = access_parse(context, desc, count, &access);
	if (result != CUDA_SUCCESS)
		return (result);
	pthread_mutex_lock(&cuda_vmm_lock);
	result = range_find(context, ptr, size, &reservation, &first,
	    &mappings);
	if (result == CUDA_SUCCESS)
		result = access_apply(ops, first, mappings, access);
	pthread_mutex_unlock(&cuda_vmm_lock);
	return (result);
}

/* A query or retain holds the same lock as unmapping and releasing. No
 * provider operation is needed to acquire a reference to existing memory. */
CUresult
cuMemGetAllocationPropertiesFromHandle(CUmemAllocationProp *prop,
    CUmemGenericAllocationHandle handle)
{
	struct cuda_vmm_physical *physical;
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	CUresult result;

	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (prop == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE,
		    "the properties output pointer is null"));
	pthread_mutex_lock(&cuda_vmm_lock);
	physical = cuda_vmm_physical_find(handle);
	if (physical == NULL)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE,
		    "no live handle names this physical allocation");
	else if (physical->context != context)
		result = cuda_vmm_refuse(CUDA_ERROR_INVALID_CONTEXT,
		    "the memory belongs to another context");
	else
		*prop = physical->prop;
	pthread_mutex_unlock(&cuda_vmm_lock);
	return (result);
}

/* Time: O(reservations + mappings). Space: O(1). The VMM lock is held. */
static CUresult
mapping_at(struct cuda_vmm_mapping **found, CUdeviceptr ptr,
    const struct CUctx_st *context)
{
	struct cuda_vmm_mapping *mapping;
	struct cuda_vmm_reservation *reservation;

	reservation = cuda_vmm_reservation_find(ptr, sizeof(unsigned char));
	if (reservation == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE,
		    "the address is outside every reservation"));
	if (reservation->context != context)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_CONTEXT,
		    "the reservation belongs to another context"));
	for (mapping = reservation->maps; mapping != NULL;
	    mapping = mapping->next) {
		if (ptr < mapping->base)
			break;
		if (ptr - mapping->base >= mapping->bytes)
			continue;
		*found = mapping;
		return (CUDA_SUCCESS);
	}
	return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE,
	    "the reserved address has no mapping"));
}

CUresult
cuMemGetAccess(unsigned long long *flags, const CUmemLocation *location,
    CUdeviceptr ptr)
{
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	struct cuda_vmm_mapping *mapping;
	CUresult result = cuda_vmm_enter(&context, &ops);

	if (result != CUDA_SUCCESS)
		return (result);
	if (flags == NULL || location == NULL ||
	    location->type != CU_MEM_LOCATION_TYPE_DEVICE)
		return (CUDA_ERROR_INVALID_VALUE);
	if (location->id != cuda_registry_ordinal(context->device))
		return (CUDA_ERROR_NOT_SUPPORTED);
	pthread_mutex_lock(&cuda_vmm_lock);
	result = mapping_at(&mapping, ptr, context);
	if (result == CUDA_SUCCESS)
		*flags = __atomic_load_n(&mapping->access, __ATOMIC_ACQUIRE);
	pthread_mutex_unlock(&cuda_vmm_lock);
	return (result);
}

static CUresult
retain_at(CUmemGenericAllocationHandle *handle, CUdeviceptr ptr,
    const struct CUctx_st *context)
{
	struct cuda_vmm_mapping *mapping;
	struct cuda_vmm_physical *physical;
	CUresult result = mapping_at(&mapping, ptr, context);

	if (result != CUDA_SUCCESS)
		return (result);
	physical = mapping->physical;
	if (physical->refs == UINT_MAX)
		return (cuda_vmm_refuse(CUDA_ERROR_OUT_OF_MEMORY,
		    "the physical allocation reference count is full"));
	physical->refs++;
	physical->handle_refs++;
	*handle = physical->handle;
	return (CUDA_SUCCESS);
}

CUresult
cuMemRetainAllocationHandle(CUmemGenericAllocationHandle *handle, void *addr)
{
	struct CUctx_st *context;
	const cuda_vmm_ops *ops;
	CUresult result;

	result = cuda_vmm_enter(&context, &ops);
	if (result != CUDA_SUCCESS)
		return (result);
	if (handle == NULL || addr == NULL)
		return (cuda_vmm_refuse(CUDA_ERROR_INVALID_VALUE,
		    "the handle output pointer or mapped address is null"));
	pthread_mutex_lock(&cuda_vmm_lock);
	result = retain_at(handle, (CUdeviceptr)(uintptr_t)addr, context);
	pthread_mutex_unlock(&cuda_vmm_lock);
	return (result);
}
