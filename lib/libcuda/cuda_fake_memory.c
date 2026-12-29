/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The fake provider, the memory model: ordinary host memory under a
 * synthetic device address.
 */
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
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
_Static_assert((FAKE_DEVICE_STEP & (FAKE_DEVICE_STEP - 1)) == 0,
    "the step of the device addresses is a power of two: the rounding masks");

static uint64_t fake_next_device = FAKE_DEVICE_BASE;

/* A nonzero pattern detects tests that assume newly allocated memory is zero. */
#define FAKE_POISON_PATTERN 0xa5

static int fake_poison;

void
cuda_fake_set_poison(int on)
{
	fake_poison = on;
}

typedef struct fake_context {
	unsigned index;
} fake_context;

struct fake_allocation {
	unsigned device;
	size_t charge;
	_Alignas(max_align_t) unsigned char data[];
};

/* All contexts on a physical device draw on the same modeled memory. */
static size_t fake_bytes_used[CUDA_NATIVE_MAX_PHYSICAL_DEVICES];

/* Take bytes of the modeled memory of a device, or refuse when its capacity
 * would be passed.  The capacity is the memory of the profile. */
static bool
fake_reserve(unsigned index, const fake_profile *profile, size_t bytes)
{
	size_t used = __atomic_load_n(&fake_bytes_used[index], __ATOMIC_RELAXED);

	/* Time: O(1) per retry.  Space: O(1). */
	while (used <= profile->memory && bytes <= profile->memory - used) {
		if (__atomic_compare_exchange_n(&fake_bytes_used[index], &used,
		    used + bytes, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
			return (true);
	}
	return (false);
}

static CUresult
fake_context_create(unsigned index, void **context)
{
	fake_context *created;

	if (context == NULL || index >= CUDA_NATIVE_MAX_PHYSICAL_DEVICES)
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
fake_allocate(void *context, size_t bytes, bool device_memory, void **object,
    uint64_t *device_ptr)
{
	fake_context *model = context;
	const fake_profile *profile;
	struct fake_allocation *memory;
	size_t charge;

	if (object == NULL || device_ptr == NULL || model == NULL || bytes == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	profile = cuda_fake_selected(model->index);
	if (profile == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	/* Keep both the synthetic range and the payload size representable. */
	if (bytes > SIZE_MAX - (FAKE_DEVICE_STEP - 1) ||
	    bytes > SIZE_MAX - sizeof(*memory))
		return (CUDA_ERROR_OUT_OF_MEMORY);
	/* Pinned host memory draws from the same pool on the shared-memory
	 * device. A discrete device has a separate host pool. */
	charge = device_memory || profile->integrated ? bytes : 0;
	if (!fake_reserve(model->index, profile, charge))
		return (CUDA_ERROR_OUT_OF_MEMORY);
	memory = calloc(1, sizeof(*memory) + bytes);
	if (memory == NULL) {
		__atomic_fetch_sub(&fake_bytes_used[model->index], charge,
		    __ATOMIC_RELAXED);
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	if (fake_poison)
		memset(memory->data, FAKE_POISON_PATTERN, bytes);
	memory->device = model->index;
	memory->charge = charge;
	*device_ptr = __atomic_fetch_add(&fake_next_device,
	    (bytes + FAKE_DEVICE_STEP - 1) & ~(FAKE_DEVICE_STEP - 1),
	    __ATOMIC_RELAXED);
	*object = memory;
	return (CUDA_SUCCESS);
}

static CUresult
fake_device_alloc(void *context, size_t bytes, void **object,
    uint64_t *device_ptr)
{
	return (fake_allocate(context, bytes, true, object, device_ptr));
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
	struct fake_allocation *memory = object;

	fake_hook_call(CUDA_FAKE_OP_FREE);
	if (memory == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	__atomic_fetch_sub(&fake_bytes_used[memory->device], memory->charge,
	    __ATOMIC_RELAXED);
	free(memory);
	return (CUDA_SUCCESS);
}

static CUresult
fake_host_alloc(void *context, size_t bytes, void **object,
    void **host_address, uint64_t *device_ptr)
{
	struct fake_allocation *memory;
	CUresult result;

	if (host_address == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	result = fake_allocate(context, bytes, false, object, device_ptr);
	if (result != CUDA_SUCCESS)
		return (result);
	memory = *object;
	*host_address = memory->data;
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
	const struct fake_allocation *memory = object;

	fake_hook_call(CUDA_FAKE_OP_READ);
	if (memory == NULL || buffer == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	memcpy(buffer, memory->data + offset, bytes);
	return (CUDA_SUCCESS);
}

static CUresult
fake_write(void *object, uint64_t offset, const void *buffer, size_t bytes)
{
	struct fake_allocation *memory = object;

	fake_hook_call(CUDA_FAKE_OP_WRITE);
	if (memory == NULL || buffer == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	memcpy(memory->data + offset, buffer, bytes);
	return (CUDA_SUCCESS);
}

/* Report modeled device memory across all contexts on the same device. */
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
	used = __atomic_load_n(&fake_bytes_used[model->index], __ATOMIC_RELAXED);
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
