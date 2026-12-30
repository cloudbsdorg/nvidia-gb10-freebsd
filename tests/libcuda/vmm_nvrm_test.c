/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * vmm_nvrm_test.c - the virtual memory backend of the nvrm provider against
 * a scripted libnvrm: what each call asks of the address space and of the
 * memory of the client, and the result of every failure libnvrm can answer
 * with.  No driver, no hardware.
 *
 * The backend is called directly (it is not exported): the context is the
 * one the library makes for its own tests.  The shared rules of the calls
 * are in vmm_test.c, on the fake backend.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_nvrm_internal.h"
#include "cuda_vmm_internal.h"
#include "t.h"

#include "vmm_nvrm_script.h"

_Static_assert(SCRIPT_MEMS > NVRM_PENDING_THRESHOLD + 2,
    "the scripted client holds the threshold of the list and a few more");

/* The record a test watches: the number of times it is handed back to the
 * allocator.  The library sources are in this program, so this free is the
 * one they call. */
static const void *watched;
static unsigned watched_frees;

void
free(void *address)
{
	static void (*real)(void *);

	if (real == NULL)
		real = (void (*)(void *))(uintptr_t)dlsym(RTLD_NEXT, "free");
	if (address != NULL && address == watched)
		watched_frees++;
	real(address);
}

static const cuda_vmm_ops *ops;
static void *context;

static void
check_granularity(void)
{
	size_t least = 0, best = 0;

	CHECK_EQ(ops->granularity(context, &least, &best), CUDA_SUCCESS);
	CHECK_EQ(least, GRANULARITY);
	CHECK_EQ(best, GRANULARITY);
	CHECK_EQ(ops->granularity(NULL, &least, &best), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->granularity(context, NULL, &best), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->granularity(context, &least, NULL), CUDA_ERROR_INVALID_VALUE);
}

static void
check_reserve(void)
{
	void *reservation = NULL;
	uint64_t va = 0;

	CHECK_EQ(ops->va_reserve(NULL, GRANULARITY, GRANULARITY, &va,
	    &reservation), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->va_reserve(context, 0, GRANULARITY, &va, &reservation),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->va_reserve(context, GRANULARITY, GRANULARITY, NULL,
	    &reservation), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->va_reserve(context, GRANULARITY, GRANULARITY, &va, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(script.reserves, 0);
	script.next_va = SCRIPT_VA_BASE + 1;
	CHECK_EQ(ops->va_reserve(context, 3 * GRANULARITY, 4 * GRANULARITY, &va,
	    &reservation), CUDA_SUCCESS);
	CHECK(reservation != NULL);
	CHECK_EQ(va, SCRIPT_VA_BASE + 4 * GRANULARITY);
	CHECK_EQ(script.reserve_params.bytes, 3 * GRANULARITY);
	CHECK_EQ(script.reserve_params.alignment, 4 * GRANULARITY);
	CHECK_EQ(script.reserve_params.fixed, 0);
	CHECK_EQ(script.reserve_params.flags, 0);
	CHECK_EQ(ops->va_release(reservation), CUDA_SUCCESS);
	CHECK_EQ(script.released_va, va);
	script.fail_reserve = NVRM_E_NOMEM;
	reservation = NULL;
	CHECK_EQ(ops->va_reserve(context, GRANULARITY, GRANULARITY, &va,
	    &reservation), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(reservation == NULL);
	CHECK(strstr(cudaNativeFailureReason(), "scripted client") != NULL);
	script.fail_reserve = NVRM_E_DENIED;
	CHECK_EQ(ops->va_reserve(context, GRANULARITY, GRANULARITY, &va,
	    &reservation), CUDA_ERROR_INVALID_VALUE);
	script.fail_reserve = 0;
	/* A release the client refuses is the result of the call, and the
	 * record of the reservation is gone all the same. */
	CHECK_EQ(ops->va_reserve(context, GRANULARITY, GRANULARITY, &va,
	    &reservation), CUDA_SUCCESS);
	script.fail_release = NVRM_E_INVAL;
	CHECK_EQ(ops->va_release(reservation), CUDA_ERROR_INVALID_VALUE);
	script.fail_release = 0;
	CHECK_EQ(ops->va_release(NULL), CUDA_ERROR_INVALID_VALUE);
}

static void
check_memory(void)
{
	void *object = NULL;
	size_t free_bytes = 0, total = 0;

	CHECK_EQ(cuda_nvrm_mem_ops.info(context, &free_bytes, &total),
	    CUDA_SUCCESS);
	CHECK_EQ(total, SCRIPT_HEAP_BYTES);
	CHECK_EQ(free_bytes, total);
	/* A report with more free than total is no report: nothing is
	 * published. */
	script.free_over_total = 1;
	free_bytes = total = 7;
	CHECK_EQ(cuda_nvrm_mem_ops.info(context, &free_bytes, &total),
	    CUDA_ERROR_UNKNOWN);
	CHECK_EQ(free_bytes, 7);
	CHECK_EQ(total, 7);
	script.free_over_total = 0;
	CHECK_EQ(cuda_nvrm_mem_ops.info(context, &free_bytes, &total),
	    CUDA_SUCCESS);

	CHECK_EQ(ops->phys_create(NULL, GRANULARITY, &object),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->phys_create(context, 0, &object), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->phys_create(context, GRANULARITY, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(script.allocs, 0);
	CHECK_EQ(ops->phys_create(context, 2 * GRANULARITY, &object),
	    CUDA_SUCCESS);
	CHECK(object != NULL);
	CHECK_EQ(script.alloc_params.kind, NVRM_MEM_VRAM);
	CHECK_EQ(script.alloc_params.bytes, 2 * GRANULARITY);
	CHECK_EQ(script.alloc_params.page_size, GRANULARITY);
	/* The copies read and write the memory through a CPU view, so the
	 * memory has one from the start. */
	CHECK_EQ(script.cpu_maps, 1);
	CHECK_EQ(script.cpu_prot, NVRM_CPU_READ | NVRM_CPU_WRITE);
	/* The memory counts as held while it exists, and not after. */
	CHECK_EQ(cuda_nvrm_mem_ops.info(context, &free_bytes, &total),
	    CUDA_SUCCESS);
	CHECK_EQ(free_bytes + 2 * GRANULARITY, total);
	CHECK_EQ(ops->phys_release(object), CUDA_SUCCESS);
	CHECK_EQ(cuda_nvrm_mem_ops.info(context, &free_bytes, &total),
	    CUDA_SUCCESS);
	CHECK_EQ(free_bytes, total);
	CHECK_EQ(script.frees, 1);
	CHECK_EQ(script.cpu_unmaps, 1);
	CHECK_EQ(ops->phys_release(NULL), CUDA_ERROR_INVALID_VALUE);
	script.fail_alloc = NVRM_E_NOMEM;
	object = NULL;
	CHECK_EQ(ops->phys_create(context, GRANULARITY, &object),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(object == NULL);
	script.fail_alloc = 0;
	/* A client that refuses the CPU view gives the memory back, and the
	 * memory is not counted as held. */
	script.fail_map_cpu = NVRM_E_NOMEM;
	object = NULL;
	CHECK_EQ(ops->phys_create(context, GRANULARITY, &object),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(object == NULL);
	CHECK_EQ(script.frees, 2);
	CHECK_EQ(script.cpu_maps, 2);
	CHECK_EQ(script.cpu_unmaps, 1);	/* a view that was never made is not unmapped */
	CHECK_EQ(cuda_nvrm_mem_ops.info(context, &free_bytes, &total),
	    CUDA_SUCCESS);
	CHECK_EQ(free_bytes, total);
	script.fail_map_cpu = 0;
}

static void
check_mapping(void)
{
	void *object = NULL, *reservation = NULL, *mapping = NULL;
	uint64_t va = 0;
	unsigned maps, unmaps;

	CHECK_EQ(ops->phys_create(context, 4 * GRANULARITY, &object),
	    CUDA_SUCCESS);
	CHECK_EQ(ops->va_reserve(context, 4 * GRANULARITY, GRANULARITY, &va,
	    &reservation), CUDA_SUCCESS);
	CHECK_EQ(ops->map(NULL, MAP_VA, object, MAP_OFFSET, MAP_BYTES, &mapping),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->map(reservation, MAP_VA, NULL, MAP_OFFSET, MAP_BYTES,
	    &mapping), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->map(reservation, MAP_VA, object, MAP_OFFSET, 0, &mapping),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(ops->map(reservation, MAP_VA, object, MAP_OFFSET, MAP_BYTES,
	    NULL), CUDA_ERROR_INVALID_VALUE);
	/* A new mapping gives the GPU nothing: the page tables stay empty. */
	maps = script.maps;
	CHECK_EQ(ops->map(reservation, MAP_VA, object, MAP_OFFSET, MAP_BYTES,
	    &mapping), CUDA_SUCCESS);
	CHECK(mapping != NULL);
	CHECK_EQ(script.maps, maps);
	CHECK_EQ(ops->protect(NULL, CU_MEM_ACCESS_FLAGS_PROT_READWRITE),
	    CUDA_ERROR_INVALID_VALUE);
	/* No access to none changes nothing. */
	unmaps = script.unmaps;
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_NONE),
	    CUDA_SUCCESS);
	CHECK_EQ(script.maps, maps);
	CHECK_EQ(script.unmaps, unmaps);
	/* Read and write: the range of the mapping, whole. */
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_READWRITE),
	    CUDA_SUCCESS);
	CHECK_EQ(script.maps, maps + 1);
	CHECK_EQ(script.map_params.va, MAP_VA);
	CHECK_EQ(script.map_params.offset, MAP_OFFSET);
	CHECK_EQ(script.map_params.length, MAP_BYTES);
	CHECK_EQ(script.map_params.flags, 0);
	/* Read only: the tables are made again. */
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_READ),
	    CUDA_SUCCESS);
	CHECK_EQ(script.unmaps, unmaps + 1);
	CHECK_EQ(script.unmapped_va, MAP_VA);
	CHECK_EQ(script.maps, maps + 2);
	CHECK_EQ(script.map_params.flags, NVRM_MAP_READ_ONLY);
	/* A client that refuses the unmap leaves the mapping as it was. */
	script.fail_unmap = NVRM_E_INVAL;
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_READWRITE),
	    CUDA_ERROR_INVALID_VALUE);
	script.fail_unmap = 0;
	CHECK_EQ(script.maps, maps + 2);
	/* A client that refuses the new tables gets the old ones back: the
	 * mapping is read only as it was, and the tables hold it. */
	script.fail_map_once = NVRM_E_NOMEM;
	maps = script.maps;
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_READWRITE),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(script.maps, maps + 2);
	CHECK_EQ(script.map_params.flags, NVRM_MAP_READ_ONLY);
	unmaps = script.unmaps;
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_NONE),
	    CUDA_SUCCESS);
	CHECK_EQ(script.unmaps, unmaps + 1);
	/* A client that refuses the old tables too leaves the range empty,
	 * and the mapping reports no access, which is true. */
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_READ),
	    CUDA_SUCCESS);
	script.fail_map = NVRM_E_NOMEM;
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_READWRITE),
	    CUDA_ERROR_OUT_OF_MEMORY);
	script.fail_map = 0;
	unmaps = script.unmaps;
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_NONE),
	    CUDA_SUCCESS);
	CHECK_EQ(script.unmaps, unmaps);
	/* The tables are empty: an unmap of the mapping asks nothing. */
	CHECK_EQ(ops->unmap(mapping), CUDA_SUCCESS);
	CHECK_EQ(script.unmaps, unmaps);
	CHECK_EQ(ops->unmap(NULL), CUDA_ERROR_INVALID_VALUE);
	/* A mapping that holds the tables unmaps them. */
	CHECK_EQ(ops->map(reservation, MAP_VA, object, MAP_OFFSET, MAP_BYTES,
	    &mapping), CUDA_SUCCESS);
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_READWRITE),
	    CUDA_SUCCESS);
	unmaps = script.unmaps;
	CHECK_EQ(ops->unmap(mapping), CUDA_SUCCESS);
	CHECK_EQ(script.unmaps, unmaps + 1);
	CHECK_EQ(ops->va_release(reservation), CUDA_SUCCESS);
	CHECK_EQ(ops->phys_release(object), CUDA_SUCCESS);
}

/* A GPU unmap the client refuses leaves the GPU with a live mapping: the
 * record of it must stay, so that the unmap can be asked again, and the
 * result of the call says what happened. */
static void
check_unmap_refused(void)
{
	void *object = NULL, *reservation = NULL, *mapping = NULL;
	uint64_t va = 0;
	unsigned unmaps;

	CHECK_EQ(ops->phys_create(context, 4 * GRANULARITY, &object),
	    CUDA_SUCCESS);
	CHECK_EQ(ops->va_reserve(context, 4 * GRANULARITY, GRANULARITY, &va,
	    &reservation), CUDA_SUCCESS);
	CHECK_EQ(ops->map(reservation, MAP_VA, object, MAP_OFFSET, MAP_BYTES,
	    &mapping), CUDA_SUCCESS);
	CHECK_EQ(ops->protect(mapping, CU_MEM_ACCESS_FLAGS_PROT_READWRITE),
	    CUDA_SUCCESS);
	unmaps = script.unmaps;
	watched = mapping;
	watched_frees = 0;
	script.fail_unmap = NVRM_E_INVAL;
	CHECK_EQ(ops->unmap(mapping), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(script.unmaps, unmaps + 1);
	CHECK_EQ(watched_frees, 0);
	if (watched_frees != 0) {	/* the record is gone: no second ask */
		watched = NULL;
		return;
	}
	/* The client answers this time: the same record is unmapped. */
	script.fail_unmap = 0;
	CHECK_EQ(ops->unmap(mapping), CUDA_SUCCESS);
	CHECK_EQ(script.unmaps, unmaps + 2);
	CHECK_EQ(script.unmapped_va, MAP_VA);
	CHECK_EQ(watched_frees, 1);
	watched = NULL;
	CHECK_EQ(ops->va_release(reservation), CUDA_SUCCESS);
	CHECK_EQ(ops->phys_release(object), CUDA_SUCCESS);
}

/* The free of a device allocation the client refuses to unmap: for the
 * caller the memory is gone (the call succeeds), the memory and its range of
 * addresses stay with the client and the record waits on the list; the next
 * call that reaches the provider asks again, and the memory is freed once. */
static void
check_device_free_refused(void)
{
	void *object = NULL, *second = NULL;
	uint64_t device_ptr = 0, first_ptr;
	unsigned frees, releases;

	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(context, 2 * GRANULARITY,
	    &object, &device_ptr), CUDA_SUCCESS);
	first_ptr = device_ptr;
	frees = script.frees;
	releases = script.releases;
	watched = object;
	watched_frees = 0;
	script.fail_unmap = NVRM_E_INVAL;
	CHECK_EQ(cuda_nvrm_mem_ops.device_free(object), CUDA_SUCCESS);
	CHECK_EQ(script.frees, frees);
	CHECK_EQ(script.releases, releases);
	CHECK_EQ(watched_frees, 0);
	CHECK_EQ(script.freed_mapped, 0);
	script.fail_unmap = 0;
	/* the next allocation asks again, once */
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(context, GRANULARITY, &second,
	    &device_ptr), CUDA_SUCCESS);
	CHECK_EQ(script.frees, frees + 1);
	CHECK_EQ(script.releases, releases + 1);
	CHECK_EQ(watched_frees, 1);
	watched = NULL;
	/* the range of the freed memory is the one released */
	CHECK_EQ(script.released_va, first_ptr);
	CHECK_EQ(cuda_nvrm_mem_ops.device_free(second), CUDA_SUCCESS);
}

/* Refused frees pile up on the list up to its bound: past it the next
 * allocation fails with the cause in the reason, and the memory is not lost;
 * when the client takes them the allocations work again.  A context that goes
 * with more of them than the text holds says how many it left out. */
static void
check_pending_threshold(void)
{
	void *other = NULL, *object = NULL, *extra = NULL;
	uint64_t device_ptr = 0;
	unsigned live = script.live_objects, i;
	const char *reason;

	CHECK_EQ(cuda_nvrm_test_context(&other), CUDA_SUCCESS);
	((nvrm_context *)other)->client = (nvrm_client *)&script;
	/* one allocation that is live while the refusals begin */
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(other, GRANULARITY, &extra,
	    &device_ptr), CUDA_SUCCESS);
	script.fail_unmap = NVRM_E_INVAL;
	for (i = 0; i < NVRM_PENDING_THRESHOLD; i++) {
		CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(other, GRANULARITY,
		    &object, &device_ptr), CUDA_SUCCESS);
		CHECK_EQ(cuda_nvrm_mem_ops.device_free(object), CUDA_SUCCESS);
	}
	CHECK_EQ(script.live_objects, live + NVRM_PENDING_THRESHOLD + 1);
	cuda_reason_clear();
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(other, GRANULARITY, &object,
	    &device_ptr), CUDA_ERROR_OUT_OF_MEMORY);
	reason = cudaNativeFailureReason();
	CHECK(reason != NULL && strstr(reason, "no new allocation") != NULL);
	CHECK_EQ(script.live_objects, live + NVRM_PENDING_THRESHOLD + 1);
	/* a free is never refused for the length of the list: one more object
	 * freed while the client refuses still waits, past the threshold */
	CHECK_EQ(cuda_nvrm_mem_ops.device_free(extra), CUDA_SUCCESS);
	CHECK_EQ(script.live_objects, live + NVRM_PENDING_THRESHOLD + 1);
	/* the client takes them: the allocations work again */
	script.fail_unmap = 0;
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(other, GRANULARITY, &object,
	    &device_ptr), CUDA_SUCCESS);
	CHECK_EQ(script.live_objects, live + 1);
	CHECK_EQ(cuda_nvrm_mem_ops.device_free(object), CUDA_SUCCESS);
	CHECK_EQ(script.live_objects, live);
	/* the context goes with more refused objects than the text holds */
	script.fail_unmap = NVRM_E_INVAL;
	for (i = 0; i < NVRM_PENDING_THRESHOLD / 2; i++) {
		CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(other, GRANULARITY,
		    &object, &device_ptr), CUDA_SUCCESS);
		CHECK_EQ(cuda_nvrm_mem_ops.device_free(object), CUDA_SUCCESS);
	}
	cuda_reason_clear();
	CHECK_EQ(cuda_nvrm_test_destroy(other), CUDA_SUCCESS);
	reason = cudaNativeFailureReason();
	/* the entries the text names and the number it says it left out add up
	 * to every object that stayed; the format is part of the check */
	CHECK(reason != NULL);
	if (reason != NULL) {
		const char *at = strstr(reason, ", and ");
		unsigned named = 0, omitted = 0;

		if (at == NULL)
			at = strstr(reason, " and ");
		CHECK(at != NULL);
		if (at != NULL) {
			CHECK_EQ(sscanf(at, "%*[ ,]and %u more", &omitted), 1);
			for (const char *entry = strstr(reason, "0x");
			    entry != NULL && entry < at;
			    entry = strstr(entry + 2, "0x"))
				named++;
			CHECK_EQ(named + omitted, NVRM_PENDING_THRESHOLD / 2);
			CHECK(omitted > 0);
		}
	}
	script.fail_unmap = 0;
}

/* An allocation that fails after the memory is mapped for the GPU, and
 * cannot unmap it, keeps the memory and its addresses with the client; the
 * unmap is asked again at the next allocation, and the memory is given back
 * once, never while the GPU has it mapped. */
static void
check_alloc_rollback_refused(void)
{
	void *object = NULL, *second = NULL;
	uint64_t device_ptr = 0;
	unsigned frees = script.frees, releases = script.releases;
	unsigned objects = script.live_objects;

	script.fail_map_cpu = NVRM_E_NOMEM;
	script.fail_unmap = NVRM_E_INVAL;
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(context, GRANULARITY, &object,
	    &device_ptr), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK(object == NULL);
	CHECK_EQ(script.frees, frees);
	CHECK_EQ(script.releases, releases);
	CHECK_EQ(script.live_objects, objects + 1);
	script.fail_unmap = 0;
	script.fail_map_cpu = 0;
	/* The next allocation asks again: the first memory goes once, and the
	 * new one is a different object that stays. */
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(context, GRANULARITY, &second,
	    &device_ptr), CUDA_SUCCESS);
	CHECK_EQ(script.frees, frees + 1);
	CHECK_EQ(script.releases, releases + 1);
	CHECK_EQ(script.live_objects, objects + 1);
	CHECK_EQ(script.freed_mapped, 0);
	CHECK_EQ(cuda_nvrm_mem_ops.device_free(second), CUDA_SUCCESS);
	CHECK_EQ(script.live_objects, objects);
	/* The same failure with a client that unmaps gives everything back. */
	script.fail_map_cpu = NVRM_E_NOMEM;
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(context, GRANULARITY, &object,
	    &device_ptr), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(script.frees, frees + 3);
	CHECK_EQ(script.live_objects, objects);
	script.fail_map_cpu = 0;
}

/* A system memory allocation that cannot say what the CPU sees of it is given
 * back; when the client refuses the unmap the memory waits to be asked
 * again, and is not lost with its only pointer. */
static void
check_host_attribute_refused(void)
{
	void *object = NULL, *second = NULL;
	void *address = NULL;
	uint64_t device_ptr = 0;
	unsigned frees = script.frees, objects = script.live_objects;

	/* the second information call is the one of the host allocation */
	script.info_fail_at = script.info_calls + 2;
	script.fail_unmap = NVRM_E_INVAL;
	CHECK_EQ(cuda_nvrm_mem_ops.host_alloc(context, GRANULARITY, &object,
	    &address, &device_ptr), CUDA_ERROR_UNKNOWN);
	script.info_fail_at = 0;
	CHECK_EQ(script.frees, frees);
	CHECK_EQ(script.live_objects, objects + 1);
	script.fail_unmap = 0;
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(context, GRANULARITY, &second,
	    &device_ptr), CUDA_SUCCESS);
	CHECK_EQ(script.frees, frees + 1);
	CHECK_EQ(script.live_objects, objects + 1);
	CHECK_EQ(script.freed_mapped, 0);
	CHECK_EQ(cuda_nvrm_mem_ops.device_free(second), CUDA_SUCCESS);
	CHECK_EQ(script.live_objects, objects);
}

/* A free is also a moment to ask again for what a client refused earlier. */
static void
check_pending_at_free(void)
{
	void *object = NULL, *kept = NULL;
	uint64_t device_ptr = 0;
	unsigned objects = script.live_objects;

	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(context, GRANULARITY, &kept,
	    &device_ptr), CUDA_SUCCESS);
	script.fail_map_cpu = NVRM_E_NOMEM;
	script.fail_unmap = NVRM_E_INVAL;
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(context, GRANULARITY, &object,
	    &device_ptr), CUDA_ERROR_OUT_OF_MEMORY);
	script.fail_map_cpu = 0;
	script.fail_unmap = 0;
	CHECK_EQ(script.live_objects, objects + 2);
	CHECK_EQ(cuda_nvrm_mem_ops.device_free(kept), CUDA_SUCCESS);
	CHECK_EQ(script.live_objects, objects);
	CHECK_EQ(script.freed_mapped, 0);
}

/* The context goes while the client still refuses: one more try is made for
 * each object, none is freed while the GPU has it mapped, and the reason of
 * the library names every allocation that stays (its size, twice).  A client
 * that unmaps by then gets the memory back. */
static void
check_pending_at_teardown(void)
{
	void *other = NULL, *object = NULL;
	uint64_t device_ptr = 0;
	unsigned unmaps, objects = script.live_objects;
	const char *reason;

	CHECK_EQ(cuda_nvrm_test_context(&other), CUDA_SUCCESS);
	((nvrm_context *)other)->client = (nvrm_client *)&script;
	script.fail_map_cpu = NVRM_E_NOMEM;
	script.fail_unmap = NVRM_E_INVAL;
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(other, GRANULARITY, &object,
	    &device_ptr), CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(other, 2 * GRANULARITY, &object,
	    &device_ptr), CUDA_ERROR_OUT_OF_MEMORY);
	script.fail_map_cpu = 0;
	unmaps = script.unmaps;
	cuda_reason_clear();
	CHECK_EQ(cuda_nvrm_test_destroy(other), CUDA_SUCCESS);
	/* the retry of the second allocation also retried the first */
	CHECK(script.unmaps > unmaps);
	CHECK_EQ(script.freed_mapped, 0);
	CHECK_EQ(script.live_objects, objects + 2);
	reason = cudaNativeFailureReason();
	CHECK(reason != NULL && strstr(reason, "(2097152 bytes)") != NULL);
	CHECK(reason != NULL && strstr(reason, "(4194304 bytes)") != NULL);
	/* the client unmaps before the context goes: the memory is given back */
	script.fail_unmap = NVRM_E_INVAL;
	CHECK_EQ(cuda_nvrm_test_context(&other), CUDA_SUCCESS);
	((nvrm_context *)other)->client = (nvrm_client *)&script;
	script.fail_map_cpu = NVRM_E_NOMEM;
	CHECK_EQ(cuda_nvrm_mem_ops.device_alloc(other, GRANULARITY, &object,
	    &device_ptr), CUDA_ERROR_OUT_OF_MEMORY);
	script.fail_map_cpu = 0;
	script.fail_unmap = 0;
	CHECK_EQ(script.live_objects, objects + 3);
	CHECK_EQ(cuda_nvrm_test_destroy(other), CUDA_SUCCESS);
	CHECK_EQ(script.live_objects, objects + 2);
	CHECK_EQ(script.freed_mapped, 0);
}

static void
check_provider_table(void)
{
	/* The provider of the library carries the backend the tests call. */
	CHECK(cuda_nvrm_provider.vmm == ops);
	CHECK(ops->granularity != NULL && ops->va_reserve != NULL &&
	    ops->va_release != NULL && ops->phys_create != NULL &&
	    ops->phys_release != NULL && ops->map != NULL &&
	    ops->unmap != NULL && ops->protect != NULL);
}

int
main(void)
{
	ops = cuda_nvrm_test_vmm_ops();
	CHECK(ops != NULL);
	CHECK_EQ(cuda_nvrm_test_context(&context), CUDA_SUCCESS);
	cudaNvrmBindApi(&scripted);
	((nvrm_context *)context)->client = (nvrm_client *)&script;
	check_provider_table();
	check_granularity();
	check_reserve();
	check_memory();
	check_mapping();
	check_unmap_refused();
	check_device_free_refused();
	check_alloc_rollback_refused();
	check_host_attribute_refused();
	check_pending_at_free();
	check_pending_at_teardown();
	check_pending_threshold();
	CHECK_EQ(cuda_nvrm_test_destroy(context), CUDA_SUCCESS);
	return (t_done("vmm_nvrm_test"));
}
