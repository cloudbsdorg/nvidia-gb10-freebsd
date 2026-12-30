/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The NVRM provider, the memory: video memory for the device, system memory
 * for the host.  The copies are made by the CPU, through the mapping of the
 * memory: no copy engine is used and no work is submitted to the GPU.
 * libcuda(3) says so.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_nvrm.h"
#include "cuda_nvrm_internal.h"

/* The mapping descriptors one context holds: one for every allocation it
 * maps into the CPU at the same time. */
#define NVRM_MAP_SLOTS 64

static CUresult
nvrm_context_create(unsigned index, void **context)
{
	nvrm_open_opts options;
	nvrm_context *created;
	char error[256];
	int rc;

	if (context == NULL || index >= cuda_nvrm_state.count)
		return (CUDA_ERROR_INVALID_VALUE);
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->device = cuda_nvrm_state.device[index];
	pthread_mutex_init(&created->queue_lock, NULL);
	pthread_mutex_init(&created->pending_lock, NULL);
	memset(&options, 0, sizeof(options));
	/* The client needs the CPU mapping: the copies are made through
	 * it.  One descriptor per allocation the context holds. */
	options.flags = NVRM_OPEN_ALLOW_MAP;
	options.map_slots = NVRM_MAP_SLOTS;
	error[0] = '\0';
	rc = cuda_nvrm_calls.client_open(created->device, &options,
	    &created->client, error, sizeof(error));
	if (rc != NVRM_OK) {
		pthread_mutex_destroy(&created->queue_lock);
		pthread_mutex_destroy(&created->pending_lock);
		free(created);
		return (cuda_nvrm_result(rc, error));
	}
	*context = created;
	return (CUDA_SUCCESS);
}

/* The reason of the library holds 256 bytes; one entry of the list at the
 * teardown ("0x<16 digits> (<20 digits> bytes), ") and the "and N more" that
 * ends it are never longer than these. */
#define NVRM_PENDING_TEXT	256
#define NVRM_PENDING_ENTRY	48
#define NVRM_PENDING_MORE	24

static CUresult nvrm_object_release(nvrm_object *object);

/* An allocation the client could not unmap for the GPU is not freed: the
 * memory and its addresses stay the client's, and the object goes on the
 * list of its context to be asked again. */
static void
nvrm_defer(nvrm_context *model, nvrm_object *object)
{
	pthread_mutex_lock(&model->pending_lock);
	object->next = model->pending;
	model->pending = object;
	model->pending_count++;
	pthread_mutex_unlock(&model->pending_lock);
}

/* Give an object back; one the client refuses goes on the list. */
static void
nvrm_release_or_defer(nvrm_context *model, nvrm_object *object)
{
	if (nvrm_object_release(object) != CUDA_SUCCESS)
		nvrm_defer(model, object);
}

/* Whether the list is full (under its lock). */
static bool
nvrm_pending_full(nvrm_context *model)
{
	bool full;

	pthread_mutex_lock(&model->pending_lock);
	full = model->pending_count >= NVRM_PENDING_THRESHOLD;
	pthread_mutex_unlock(&model->pending_lock);
	return (full);
}

/* Ask again for every pending object; the ones the client still refuses
 * stay.  The count keeps every object that is still waiting, the ones this
 * call holds as well: it falls only when the client has taken one, so
 * another thread cannot allocate past the threshold while the retry runs.
 * Time: O(pending), one call to the client for each (the list is about the
 * threshold long, and a free asks the others before it adds its own);
 * Space: O(1). */
static void
nvrm_pending_retry(nvrm_context *model)
{
	nvrm_object *list, *object, *next;
	bool released;

	pthread_mutex_lock(&model->pending_lock);
	list = model->pending;
	model->pending = NULL;
	pthread_mutex_unlock(&model->pending_lock);
	for (object = list; object != NULL; object = next) {
		next = object->next;
		/* the client is asked with the lock dropped: its unmap can be
		 * slow, and may call back into the context */
		released = nvrm_object_release(object) == CUDA_SUCCESS;
		pthread_mutex_lock(&model->pending_lock);
		if (released) {
			model->pending_count--;
		} else {
			object->next = model->pending;
			model->pending = object;
		}
		pthread_mutex_unlock(&model->pending_lock);
	}
}

/* The context goes: one more try, then what the client still refuses is
 * named (its address and size) in the reason of the library; the client
 * closes the memory with its handle. */
static void
nvrm_pending_close(nvrm_context *model)
{
	nvrm_object *object;
	char text[NVRM_PENDING_TEXT];
	size_t used = 0;
	unsigned more = 0;

	nvrm_pending_retry(model);
	text[0] = '\0';
	while ((object = model->pending) != NULL) {
		model->pending = object->next;
		if (used + NVRM_PENDING_ENTRY + NVRM_PENDING_MORE <=
		    sizeof(text))
			used += (size_t)snprintf(text + used, sizeof(text) - used,
			    "%s0x%llx (%zu bytes)", used == 0 ? "the resource "
			    "manager did not unmap for the GPU, closed with the "
			    "client: " : ", ", (unsigned long long)object->va,
			    object->bytes);
		else
			more++;
		free(object);
	}
	model->pending_count = 0;
	if (more != 0)
		(void)snprintf(text + used, sizeof(text) - used, " and %u more",
		    more);
	if (text[0] != '\0')
		cuda_reason_set(text);
}

CUresult
cuda_nvrm_context_destroy(void *context)
{
	nvrm_context *model = context;
	CUresult result = CUDA_SUCCESS;

	if (model == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	/* The queue is closed whatever the answer, and the context is gone all
	 * the same. */
	result = cuda_nvrm_compute_close(model);
	cuda_nvrm_sync_context_close(model);
	nvrm_pending_close(model);
	cuda_nvrm_calls.client_close(model->client);
	pthread_mutex_destroy(&model->queue_lock);
	pthread_mutex_destroy(&model->pending_lock);
	free(model);
	return (result);
}

/* One allocation: the memory of the RM, the address the GPU knows it by,
 * and the view the CPU reads and writes. */
static CUresult
nvrm_allocate(nvrm_context *model, uint32_t kind, size_t bytes,
    nvrm_object **object, void **cpu_address, uint64_t *device_ptr)
{
	nvrm_mem_params parameters;
	nvrm_mem_info information;
	nvrm_va_params reservation;
	nvrm_gpu_map_params mapping;
	nvrm_object *created;
	nvrm_mem *memory = NULL;
	uint64_t va = 0;
	void *address = NULL;
	int rc;

	nvrm_pending_retry(model);
	if (nvrm_pending_full(model)) {
		cuda_reason_set("the resource manager has not unmapped the "
		    "allocations freed before for the GPU: no new allocation "
		    "until it has");
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->owner = model;
	memset(&parameters, 0, sizeof(parameters));
	parameters.kind = kind;
	parameters.bytes = bytes;
	rc = cuda_nvrm_calls.mem_alloc(model->client, &parameters, &memory);
	if (rc != NVRM_OK) {
		free(created);
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(model->client)));
	}
	memset(&information, 0, sizeof(information));
	rc = cuda_nvrm_calls.mem_info_get(memory, &information);
	if (rc != NVRM_OK) {
		cuda_nvrm_calls.mem_free(memory);
		free(created);
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(model->client)));
	}
	/* The address the GPU knows the memory by: a range of the client's
	 * address space, at the page size the object got. */
	memset(&reservation, 0, sizeof(reservation));
	reservation.bytes = information.bytes;
	reservation.alignment = information.page_size;
	rc = cuda_nvrm_calls.va_reserve(model->client, &reservation, &va);
	if (rc != NVRM_OK) {
		cuda_nvrm_calls.mem_free(memory);
		free(created);
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(model->client)));
	}
	memset(&mapping, 0, sizeof(mapping));
	mapping.va = va;
	rc = cuda_nvrm_calls.mem_map_gpu(memory, &mapping);
	if (rc != NVRM_OK) {
		(void)cuda_nvrm_calls.va_release(model->client, va);
		cuda_nvrm_calls.mem_free(memory);
		free(created);
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(model->client)));
	}
	/* The view the CPU reads and writes.  The copies are made through
	 * it, and the caller writes into it for a host allocation. */
	rc = cuda_nvrm_calls.mem_map_cpu(memory, NVRM_CPU_READ | NVRM_CPU_WRITE,
	    &address);
	if (rc != NVRM_OK) {
		/* Memory the GPU still has mapped is not given back, nor its
		 * addresses: the object waits on the list of the context for
		 * the unmap to be asked again. */
		created->client = model->client;
		created->memory = memory;
		created->va = va;
		created->bytes = information.bytes;
		nvrm_release_or_defer(model, created);
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(model->client)));
	}
	created->client = model->client;
	created->memory = memory;
	created->va = va;
	created->bytes = information.bytes;
	*object = created;
	*cpu_address = address;
	*device_ptr = va;
	return (CUDA_SUCCESS);
}

/* Give the memory back: the GPU mapping first.  A client that refuses that
 * unmap keeps the memory, its addresses and the record, and the call can
 * be made again. */
static CUresult
nvrm_object_release(nvrm_object *object)
{
	int rc = cuda_nvrm_calls.mem_unmap_gpu(object->memory, object->va);

	if (rc != NVRM_OK)
		return (cuda_nvrm_result(rc,
		    cuda_nvrm_calls.client_errmsg(object->client)));
	(void)cuda_nvrm_calls.mem_unmap_cpu(object->memory);
	(void)cuda_nvrm_calls.va_release(object->client, object->va);
	cuda_nvrm_calls.mem_free(object->memory);
	free(object);
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_device_alloc(void *context, size_t bytes, void **object,
    uint64_t *device_ptr)
{
	nvrm_context *model = context;
	nvrm_object *allocation = NULL;
	void *address = NULL;
	CUresult result;

	if (model == NULL || object == NULL || device_ptr == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (bytes == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	result = nvrm_allocate(model, NVRM_MEM_VRAM, bytes, &allocation,
	    &address, device_ptr);
	if (result != CUDA_SUCCESS)
		return (result);
	*object = allocation;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_device_free(void *object)
{
	nvrm_object *allocation = object;

	nvrm_context *model;

	if (allocation == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	model = allocation->owner;
	if (model == NULL)
		return (nvrm_object_release(allocation));
	/* The memory the caller gives back is gone for the caller.  The only
	 * answer a release can refuse is the unmap for the GPU, and the object
	 * waits on the list for it; the others on the list are asked first, so
	 * that this object is not tried twice in one call. */
	nvrm_pending_retry(model);
	nvrm_release_or_defer(model, allocation);
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_host_alloc(void *context, size_t bytes, void **object,
    void **host_address, uint64_t *device_ptr)
{
	nvrm_context *model = context;
	nvrm_mem_info information;
	nvrm_object *allocation = NULL;
	void *address = NULL;
	CUresult result;

	if (model == NULL || object == NULL || host_address == NULL ||
	    device_ptr == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (bytes == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	result = nvrm_allocate(model, NVRM_MEM_SYSMEM, bytes, &allocation,
	    &address, device_ptr);
	if (result != CUDA_SUCCESS)
		return (result);
	/* The caller writes to the address with ordinary stores, so the
	 * memory must be one the CPU may write as ordinary memory. */
	memset(&information, 0, sizeof(information));
	if (cuda_nvrm_calls.mem_info_get(allocation->memory, &information) !=
	    NVRM_OK) {
		nvrm_release_or_defer(model, allocation);
		cuda_reason_set("the resource manager did not report the "
		    "attribute of the memory it made");
		return (CUDA_ERROR_UNKNOWN);
	}
	if (information.cpu_attr == NVRM_ATTR_DEVICE) {
		nvrm_release_or_defer(model, allocation);
		cuda_reason_set("the system memory of this device is device "
		    "memory for the CPU: the caller cannot write it with "
		    "ordinary stores");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	*host_address = address;
	*object = allocation;
	return (CUDA_SUCCESS);
}

static CUresult
nvrm_host_free(void *object)
{
	return (nvrm_device_free(object));
}

static CUresult
nvrm_read(void *object, uint64_t offset, void *buffer, size_t bytes)
{
	nvrm_object *allocation = object;

	if (allocation == NULL || buffer == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (offset > allocation->bytes || bytes > allocation->bytes - offset)
		return (CUDA_ERROR_INVALID_VALUE);
	return (cuda_nvrm_result(cuda_nvrm_calls.mem_read(allocation->memory,
	    offset, buffer, bytes),
	    cuda_nvrm_calls.client_errmsg(allocation->client)));
}

static CUresult
nvrm_write(void *object, uint64_t offset, const void *buffer, size_t bytes)
{
	nvrm_object *allocation = object;

	if (allocation == NULL || buffer == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (offset > allocation->bytes || bytes > allocation->bytes - offset)
		return (CUDA_ERROR_INVALID_VALUE);
	return (cuda_nvrm_result(cuda_nvrm_calls.mem_write(allocation->memory,
	    offset, buffer, bytes),
	    cuda_nvrm_calls.client_errmsg(allocation->client)));
}

/* Read the device-wide pool each time when the resource manager answers it:
 * allocation and release accounting belongs to the allocator that serves
 * every context and process. */
static CUresult
nvrm_info_bytes(void *context, size_t *free_bytes, size_t *total_bytes)
{
	nvrm_context *model = context;
	uint64_t free, total;
	int rc;

	if (model == NULL || free_bytes == NULL || total_bytes == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (cuda_nvrm_calls.device_memory_info == NULL)
		return (cuda_nvrm_result(NVRM_E_NOTSUP,
		    "libnvrm does not provide a live memory query"));
	rc = cuda_nvrm_calls.device_memory_info(model->device, &free, &total);
	if (rc != NVRM_OK)
		return (cuda_nvrm_result(rc,
		    "the native allocator did not report device memory"));
	if (total > SIZE_MAX || free > total)
		return (cuda_nvrm_result(NVRM_E_IO,
		    "the native memory report is not a size_t pair with the "
		    "free memory within the total"));
	*free_bytes = (size_t)free;
	*total_bytes = (size_t)total;
	return (CUDA_SUCCESS);
}

const cuda_mem_ops cuda_nvrm_mem_ops = {
	.context_create = nvrm_context_create,
	.context_destroy = cuda_nvrm_context_destroy,
	.device_alloc = nvrm_device_alloc,
	.device_free = nvrm_device_free,
	.host_alloc = nvrm_host_alloc,
	.host_free = nvrm_host_free,
	.read = nvrm_read,
	.write = nvrm_write,
	.info = nvrm_info_bytes
};
