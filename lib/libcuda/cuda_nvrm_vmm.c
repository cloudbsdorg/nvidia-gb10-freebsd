/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The NVRM provider, the virtual memory backend: a range of the address
 * space of the RM client, video memory with no address, and the page tables
 * of the GPU filled for the part of the memory a mapping shows.  What the
 * GPU may do through a mapping is what its page table entries allow: no
 * access leaves the range unmapped for the GPU, read access maps it read
 * only, read and write access maps it whole.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_internal.h"
#include "cuda_vmm_internal.h"

/* The size of a mapping and of the memory behind it: two mebibytes, the
 * large page of the GPU. */
#define NVRM_VMM_GRANULARITY	((uint64_t)2 << 20)

bool
cuda_nvrm_vmm_page_supported(const nvrm_list *pages)
{
	if (!NVRM_HAVE(*pages) || pages->count > NVRM_MAX_CLASSES)
		return (false);
	for (uint32_t i = 0; i < pages->count; i++) {
		if (pages->value[i] == NVRM_VMM_GRANULARITY)
			return (true);
	}
	return (false);
}

/* A range of the address space of a client. */
typedef struct nvrm_reservation {
	nvrm_client *client;
	uint64_t va;
} nvrm_reservation;

/* One mapping: the memory, where it is shown and what the GPU may do. */
typedef struct nvrm_vmm_mapping {
	nvrm_object *object;
	uint64_t va;
	uint64_t offset;
	uint64_t bytes;
	int mapped;		/* the page tables hold the range */
	unsigned access;	/* what the page tables allow: CUmemAccess_flags */
} nvrm_vmm_mapping;

static CUresult
nvrm_vmm_granularity(void *context, size_t *minimum, size_t *recommended)
{
	if (context == NULL || minimum == NULL || recommended == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	*minimum = (size_t)NVRM_VMM_GRANULARITY;
	*recommended = (size_t)NVRM_VMM_GRANULARITY;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_vmm_va_reserve(void *context, size_t bytes, size_t alignment,
    uint64_t *va, void **reservation)
{
	nvrm_context *model = context;
	nvrm_reservation *created;
	nvrm_va_params parameters;
	uint64_t address = 0;
	int rc;

	if (model == NULL || va == NULL || reservation == NULL || bytes == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	memset(&parameters, 0, sizeof(parameters));
	parameters.bytes = bytes;
	parameters.alignment = alignment;
	rc = cuda_nvrm_calls.va_reserve(model->client, &parameters, &address);
	if (rc != NVRM_OK) {
		free(created);
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(model->client)));
	}
	created->client = model->client;
	created->va = address;
	*va = address;
	*reservation = created;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_vmm_va_release(void *reservation)
{
	nvrm_reservation *held = reservation;
	CUresult result;

	if (held == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_nvrm_result(cuda_nvrm_calls.va_release(held->client,
	    held->va), cuda_nvrm_calls.client_errmsg(held->client));
	free(held);
	return (result);
}

/* Video memory with no address of its own: no range of the address space.
 * The memory has a view for the CPU from the start, as every allocation of
 * the library has: the copies and the fills of the library read and write
 * the memory through it (nvrm_read and nvrm_write), whatever mapping the
 * GPU has of it later. */
static CUresult
nvrm_vmm_phys_create(void *context, size_t bytes, void **object)
{
	nvrm_context *model = context;
	nvrm_mem_params parameters;
	nvrm_object *created;
	nvrm_mem *memory = NULL;
	void *view = NULL;
	int rc;

	if (model == NULL || object == NULL || bytes == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	memset(&parameters, 0, sizeof(parameters));
	parameters.kind = NVRM_MEM_VRAM;
	parameters.bytes = bytes;
	parameters.page_size = NVRM_VMM_GRANULARITY;
	rc = cuda_nvrm_calls.mem_alloc(model->client, &parameters, &memory);
	if (rc != NVRM_OK) {
		free(created);
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(model->client)));
	}
	rc = cuda_nvrm_calls.mem_map_cpu(memory, NVRM_CPU_READ | NVRM_CPU_WRITE,
	    &view);
	if (rc != NVRM_OK) {
		cuda_nvrm_calls.mem_free(memory);
		free(created);
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(model->client)));
	}
	created->client = model->client;
	created->memory = memory;
	created->bytes = bytes;
	*object = created;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_vmm_phys_release(void *object)
{
	nvrm_object *held = object;

	if (held == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	/* The memory goes whatever the unmap says: a view that cannot be
	 * given back is released with the memory by the client. */
	(void)cuda_nvrm_calls.mem_unmap_cpu(held->memory);
	cuda_nvrm_calls.mem_free(held->memory);
	free(held);
	return (CUDA_SUCCESS);
}

/* Fill the page tables for the range of a mapping, read only or not. */
static CUresult
vmm_gpu_map(nvrm_vmm_mapping *mapping, uint32_t flags)
{
	nvrm_gpu_map_params parameters;

	memset(&parameters, 0, sizeof(parameters));
	parameters.flags = flags;
	parameters.va = mapping->va;
	parameters.offset = mapping->offset;
	parameters.length = mapping->bytes;
	return (cuda_nvrm_result(cuda_nvrm_calls.mem_map_gpu(
	    mapping->object->memory, &parameters),
	    cuda_nvrm_calls.client_errmsg(mapping->object->client)));
}

static CUresult
vmm_gpu_unmap(nvrm_vmm_mapping *mapping)
{
	return (cuda_nvrm_result(cuda_nvrm_calls.mem_unmap_gpu(
	    mapping->object->memory, mapping->va),
	    cuda_nvrm_calls.client_errmsg(mapping->object->client)));
}

/* A new mapping gives the GPU no access until the access is set: the page
 * tables stay empty for the range. */
static CUresult
nvrm_vmm_map(void *reservation, uint64_t va, void *object, uint64_t offset,
    size_t bytes, void **mapping)
{
	nvrm_vmm_mapping *created;

	if (reservation == NULL || object == NULL || mapping == NULL ||
	    bytes == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->object = object;
	created->va = va;
	created->offset = offset;
	created->bytes = bytes;
	*mapping = created;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_vmm_unmap(void *mapping)
{
	nvrm_vmm_mapping *held = mapping;
	CUresult result = CUDA_SUCCESS;

	if (held == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	/* A client that refuses the unmap leaves the GPU with its mapping:
	 * the record stays, so that the unmap can be asked again. */
	if (held->mapped) {
		result = vmm_gpu_unmap(held);
		if (result != CUDA_SUCCESS)
			return (result);
	}
	free(held);
	return (CUDA_SUCCESS);
}

/* The page tables of a mapping for an access: none leaves them empty. */
static CUresult
vmm_tables_make(nvrm_vmm_mapping *held, unsigned access)
{
	CUresult result;

	if (access == CU_MEM_ACCESS_FLAGS_PROT_NONE)
		return (CUDA_SUCCESS);
	result = vmm_gpu_map(held, access == CU_MEM_ACCESS_FLAGS_PROT_READ ?
	    NVRM_MAP_READ_ONLY : 0);
	if (result == CUDA_SUCCESS)
		held->mapped = 1;
	return (result);
}

/* The page tables are made again: a range is mapped read only or read and
 * write for its whole life in them.  A client that refuses the new tables
 * gets the old ones back, and the access the mapping holds is the one the
 * tables have. */
static CUresult
nvrm_vmm_protect(void *mapping, unsigned access)
{
	nvrm_vmm_mapping *held = mapping;
	unsigned old;
	CUresult result = CUDA_SUCCESS;

	if (held == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (access == held->access)
		return (CUDA_SUCCESS);
	old = held->access;
	if (held->mapped) {
		result = vmm_gpu_unmap(held);
		if (result != CUDA_SUCCESS)
			return (result);
		held->mapped = 0;
		held->access = CU_MEM_ACCESS_FLAGS_PROT_NONE;
	}
	result = vmm_tables_make(held, access);
	if (result == CUDA_SUCCESS) {
		held->access = access;
		return (CUDA_SUCCESS);
	}
	if (vmm_tables_make(held, old) == CUDA_SUCCESS)
		held->access = old;
	return (result);
}

const cuda_vmm_ops cuda_nvrm_vmm_ops = {
	.granularity = nvrm_vmm_granularity,
	.va_reserve = nvrm_vmm_va_reserve,
	.va_release = nvrm_vmm_va_release,
	.phys_create = nvrm_vmm_phys_create,
	.phys_release = nvrm_vmm_phys_release,
	.map = nvrm_vmm_map,
	.unmap = nvrm_vmm_unmap,
	.protect = nvrm_vmm_protect
};
