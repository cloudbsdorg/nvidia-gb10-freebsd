/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The fake provider, the memory model: ordinary host memory under a
 * synthetic device address.
 */
#include <sys/param.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_fake_internal.h"

/*
 * The fake memory: ordinary host memory under a synthetic device address.
 * The addresses are above the user address space, so a device pointer is
 * never mistaken for a host pointer, and they are test data, not hardware
 * measurements.
 */
#define FAKE_DEVICE_BASE	0x8000000000000000ULL
#define FAKE_DEVICE_STEP	0x1000ULL

static uint64_t fake_next_device = FAKE_DEVICE_BASE;

/* A test makes fresh memory hold garbage, like the memory of a real device. */
static int fake_poison;

void
cuda_fake_set_poison(int on)
{
	fake_poison = on;
}

typedef struct fake_context {
	unsigned index;
} fake_context;

/* Contexts on one device share its capacity. */
static size_t in_use[CUDA_NATIVE_MAX_PHYSICAL_DEVICES];

struct fake_block {
	unsigned index;
	size_t bytes;
	_Alignas(max_align_t) unsigned char data[];
};

static int
reserve_bytes(unsigned index, size_t bytes)
{
	const fake_profile *profile = cuda_fake_selected(index);
	size_t used = __atomic_load_n(&in_use[index], __ATOMIC_RELAXED);

	if (profile == NULL)
		return (0);
	while (used <= profile->memory && bytes <= profile->memory - used) {
		if (__atomic_compare_exchange_n(&in_use[index], &used,
		    used + bytes, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
			return (1);
	}
	return (0);
}

static CUresult
fake_context_create(unsigned index, void **context)
{
	fake_context *created;

	if (context == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (index >= CUDA_NATIVE_MAX_PHYSICAL_DEVICES)
		return (CUDA_ERROR_INVALID_VALUE);
	created = calloc(1, sizeof(*created));
	if (created == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	created->index = index;
	*context = created;
	return (CUDA_SUCCESS);
}

static CUresult
fake_context_destroy(void *context)
{
	if (context == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	free(context);
	return (CUDA_SUCCESS);
}

static CUresult
fake_device_alloc(void *context, size_t bytes, void **object,
    uint64_t *device_ptr)
{
	fake_context *model = context;
	struct fake_block *block;

	if (object == NULL || device_ptr == NULL || model == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (bytes == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	if (bytes > SIZE_MAX - sizeof(*block) ||
	    !reserve_bytes(model->index, bytes))
		return (CUDA_ERROR_OUT_OF_MEMORY);
	block = calloc(1, sizeof(*block) + bytes);
	if (block == NULL) {
		__atomic_fetch_sub(&in_use[model->index], bytes, __ATOMIC_RELAXED);
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	block->index = model->index;
	block->bytes = bytes;
	if (fake_poison)
		memset(block->data, 0xa5, bytes);
	*object = block->data;
	/* Any thread allocates: the addresses are handed out atomically (two
	 * allocations never share one) and so is the device byte count. */
	*device_ptr = __atomic_fetch_add(&fake_next_device,
	    roundup2(bytes, FAKE_DEVICE_STEP), __ATOMIC_RELAXED);
	return (CUDA_SUCCESS);
}

#ifdef CUDA_NATIVE_TESTING
static pthread_mutex_t fake_hook_lock = PTHREAD_MUTEX_INITIALIZER;
static cuda_fake_hook fake_hook;
static void *fake_hook_user;

void
cuda_fake_set_hook(cuda_fake_hook hook, void *user)
{
	pthread_mutex_lock(&fake_hook_lock);
	fake_hook = hook;
	fake_hook_user = user;
	pthread_mutex_unlock(&fake_hook_lock);
}

/* The hook and its user pointer are read as one pair. */
static void
fake_hook_call(int op)
{
	cuda_fake_hook hook;
	void *user;

	pthread_mutex_lock(&fake_hook_lock);
	hook = fake_hook;
	user = fake_hook_user;
	pthread_mutex_unlock(&fake_hook_lock);
	if (hook != NULL)
		hook(op, user);
}
#else
#define fake_hook_call(op)	((void)0)
#endif

static CUresult
fake_device_free(void *object)
{
	struct fake_block *block;

	fake_hook_call(CUDA_FAKE_OP_FREE);
	if (object == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	block = (struct fake_block *)
	    ((char *)object - offsetof(struct fake_block, data));

	__atomic_fetch_sub(&in_use[block->index], block->bytes, __ATOMIC_RELAXED);
	free(block);
	return (CUDA_SUCCESS);
}

static CUresult
fake_host_alloc(void *context, size_t bytes, void **object,
    void **host_address, uint64_t *device_ptr)
{
	uint64_t pointer = 0;
	CUresult result;

	if (host_address == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = fake_device_alloc(context, bytes, object, &pointer);
	if (result != CUDA_SUCCESS)
		return (result);
	/* The host memory is the memory of the allocation: the caller
	 * writes to it with ordinary stores. */
	*host_address = *object;
	*device_ptr = pointer;
	return (CUDA_SUCCESS);
}

static CUresult
fake_host_free(void *object)
{
	return (fake_device_free(object));
}

static CUresult
fake_read(void *object, uint64_t offset, void *buffer, size_t bytes)
{
	fake_hook_call(CUDA_FAKE_OP_READ);
	if (object == NULL || buffer == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	memcpy(buffer, (const unsigned char *)object + offset, bytes);
	return (CUDA_SUCCESS);
}

static CUresult
fake_write(void *object, uint64_t offset, const void *buffer, size_t bytes)
{
	fake_hook_call(CUDA_FAKE_OP_WRITE);
	if (object == NULL || buffer == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	memcpy((unsigned char *)object + offset, buffer, bytes);
	return (CUDA_SUCCESS);
}

/* The memory of the device: the size of the profile and what this
 * library's own allocations hold of it. */
static CUresult
fake_info(void *context, size_t *free_bytes, size_t *total_bytes)
{
	fake_context *model = context;
	const fake_profile *profile;
	size_t total, used;

	if (free_bytes == NULL || total_bytes == NULL || model == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	profile = cuda_fake_selected(model->index);
	if (profile == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	total = profile->memory;
	used = __atomic_load_n(&in_use[model->index], __ATOMIC_RELAXED);
	*total_bytes = total;
	/* The free memory is what the allocations of this library do not
	 * hold: nothing else holds any of it. */
	if (used >= total)
		*free_bytes = 0;
	else
		*free_bytes = total - used;
	return (CUDA_SUCCESS);
}

const cuda_mem_ops cuda_fake_mem_ops = {
	.context_create = fake_context_create,
	.context_destroy = fake_context_destroy,
	.device_alloc = fake_device_alloc,
	.device_free = fake_device_free,
	.host_alloc = fake_host_alloc,
	.host_free = fake_host_free,
	.read = fake_read,
	.write = fake_write,
	.info = fake_info
};
