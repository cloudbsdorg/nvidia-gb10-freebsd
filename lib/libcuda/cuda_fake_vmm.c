/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The fake provider, the virtual memory backend: ranges of synthetic
 * addresses in a space of their own, and ordinary host memory for the
 * physical memory.  A mapping needs nothing of the provider: the memory a
 * range shows is the memory of its object, which the shared code reads and
 * writes through the allocation it keeps for the mapping.
 */
#include <stdint.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_fake_internal.h"
#include "cuda_vmm_internal.h"

/* The addresses the fake provider reserves: above the ones of its device
 * allocations, so a reserved range never meets an allocation. */
#define FAKE_VA_BASE		0x9000000000000000ULL
/* The size of a mapping: two mebibytes, as a GPU maps the memory it
 * addresses by the large page. */
#define FAKE_VMM_GRANULARITY	((size_t)2 << 20)

static uint64_t fake_next_va = FAKE_VA_BASE;

static CUresult
fake_granularity(void *context, size_t *minimum, size_t *recommended)
{
	if (context == NULL || minimum == NULL || recommended == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	*minimum = FAKE_VMM_GRANULARITY;
	*recommended = FAKE_VMM_GRANULARITY;
	return (CUDA_SUCCESS);
}

static CUresult
fake_va_reserve(void *context, size_t bytes, size_t alignment, uint64_t *va,
    void **reservation)
{
	uint64_t base, next;

	if (context == NULL || va == NULL || reservation == NULL ||
	    bytes == 0 || alignment == 0 || (alignment & (alignment - 1)) != 0)
		return (CUDA_ERROR_INVALID_VALUE);
	/* Any thread reserves: the ranges are cut one after the other and
	 * never overlap. */
	base = __atomic_load_n(&fake_next_va, __ATOMIC_RELAXED);
	do {
		uint64_t aligned = (base + alignment - 1) & ~(uint64_t)(alignment - 1);

		if (aligned < base || bytes > UINT64_MAX - aligned)
			return (CUDA_ERROR_OUT_OF_MEMORY);
		next = aligned + bytes;
		*va = aligned;
	} while (!__atomic_compare_exchange_n(&fake_next_va, &base, next, 0,
	    __ATOMIC_RELAXED, __ATOMIC_RELAXED));
	*reservation = NULL;
	return (CUDA_SUCCESS);
}

static CUresult
fake_va_release(void *reservation)
{
	(void)reservation;
	return (CUDA_SUCCESS);
}

static CUresult
fake_phys_create(void *context, size_t bytes, void **object)
{
	uint64_t unused = 0;

	return (cuda_fake_mem_ops.device_alloc(context, bytes, object,
	    &unused));
}

static CUresult
fake_phys_release(void *object)
{
	return (cuda_fake_mem_ops.device_free(object));
}

static CUresult
fake_map(void *reservation, uint64_t va, void *object, uint64_t offset,
    size_t bytes, void **mapping)
{
	(void)reservation;
	(void)va;
	(void)offset;
	if (object == NULL || bytes == 0 || mapping == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	*mapping = NULL;
	return (CUDA_SUCCESS);
}

#ifdef CUDA_NATIVE_TESTING
/* The unmap and protect calls a test makes fail. */
static unsigned unmap_failures, unmap_calls;
static unsigned protect_failures;

void
cuda_fake_vmm_fail_unmap(unsigned count)
{
	unmap_failures = count;
}

unsigned
cuda_fake_vmm_unmap_calls(void)
{
	return (unmap_calls);
}

void
cuda_fake_vmm_fail_protect(unsigned count)
{
	protect_failures = count;
}
#endif

static CUresult
fake_unmap(void *mapping)
{
	(void)mapping;
#ifdef CUDA_NATIVE_TESTING
	unmap_calls++;
	if (unmap_failures != 0) {
		unmap_failures--;
		return (CUDA_ERROR_UNKNOWN);
	}
#endif
	return (CUDA_SUCCESS);
}

static CUresult
fake_protect(void *mapping, unsigned access)
{
	(void)mapping;
	(void)access;
#ifdef CUDA_NATIVE_TESTING
	if (protect_failures != 0) {
		protect_failures--;
		return (CUDA_ERROR_UNKNOWN);
	}
#endif
	return (CUDA_SUCCESS);
}

const cuda_vmm_ops cuda_fake_vmm_ops = {
	.granularity = fake_granularity,
	.va_reserve = fake_va_reserve,
	.va_release = fake_va_release,
	.phys_create = fake_phys_create,
	.phys_release = fake_phys_release,
	.map = fake_map,
	.unmap = fake_unmap,
	.protect = fake_protect
};
