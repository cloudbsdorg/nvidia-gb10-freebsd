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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_nvrm_internal.h"
#include "cuda_vmm_internal.h"
#include "t.h"

/* The addresses the scripted client hands out, and the memory it makes. */
#define SCRIPT_VA_BASE	0x200000000ULL
/* The mapping of the tests: where, from where in the memory, how long. */
#define MAP_VA		0x400000ULL
#define MAP_OFFSET	0x200000ULL
#define MAP_BYTES	0x400000ULL
#define GRANULARITY	((size_t)2 << 20)
/* The scripted device has room for the successful VMM allocations. */
#define SCRIPT_HEAP_BYTES (4 * GRANULARITY)

static struct {
	int fail_reserve, fail_release, fail_alloc;
	int fail_map, fail_unmap, fail_map_once, fail_map_cpu;
	int free_over_total;
	unsigned reserves, releases, allocs, frees, maps, unmaps;
	unsigned cpu_maps, cpu_unmaps;
	unsigned cpu_prot;
	nvrm_va_params reserve_params;
	nvrm_mem_params alloc_params;
	nvrm_gpu_map_params map_params;
	uint64_t released_va, unmapped_va, next_va;
	uint64_t live_bytes;
	int token;
} script;

static int
s_va_reserve(nvrm_client *cl, const nvrm_va_params *p, uint64_t *va)
{
	(void)cl;
	script.reserves++;
	script.reserve_params = *p;
	if (script.fail_reserve != 0)
		return (script.fail_reserve);
	script.next_va = (script.next_va + p->alignment - 1) &
	    ~(p->alignment - 1);
	*va = script.next_va;
	script.next_va += p->bytes;
	return (NVRM_OK);
}

static int
s_va_release(nvrm_client *cl, uint64_t va)
{
	(void)cl;
	script.releases++;
	script.released_va = va;
	return (script.fail_release);
}

static int
s_mem_alloc(nvrm_client *cl, const nvrm_mem_params *p, nvrm_mem **memp)
{
	(void)cl;
	script.allocs++;
	script.alloc_params = *p;
	if (script.fail_alloc != 0)
		return (script.fail_alloc);
	script.live_bytes = p->bytes;
	*memp = (nvrm_mem *)&script.token;
	return (NVRM_OK);
}

static void
s_mem_free(nvrm_mem *mem)
{
	CHECK(mem == (nvrm_mem *)&script.token);
	script.frees++;
	script.live_bytes = 0;
}

static int
s_device_memory_info(const nvrm_device *device, uint64_t *free_bytes,
    uint64_t *total_bytes)
{
	(void)device;
	*total_bytes = SCRIPT_HEAP_BYTES;
	*free_bytes = *total_bytes - script.live_bytes;
	if (script.free_over_total != 0)
		*free_bytes = *total_bytes + 1;
	return (NVRM_OK);
}

static int
s_map_gpu(nvrm_mem *mem, const nvrm_gpu_map_params *p)
{
	CHECK(mem == (nvrm_mem *)&script.token);
	script.maps++;
	script.map_params = *p;
	if (script.fail_map_once != 0) {
		int rc = script.fail_map_once;

		script.fail_map_once = 0;
		return (rc);
	}
	return (script.fail_map);
}

static int
s_unmap_gpu(nvrm_mem *mem, uint64_t va)
{
	CHECK(mem == (nvrm_mem *)&script.token);
	script.unmaps++;
	script.unmapped_va = va;
	return (script.fail_unmap);
}

/* The CPU view of the memory: the copies of the library go through it. */
static int
s_map_cpu(nvrm_mem *mem, unsigned prot, void **addr)
{
	CHECK(mem == (nvrm_mem *)&script.token);
	script.cpu_maps++;
	script.cpu_prot = prot;
	if (script.fail_map_cpu != 0)
		return (script.fail_map_cpu);
	*addr = &script.token;
	return (NVRM_OK);
}

static int
s_unmap_cpu(nvrm_mem *mem)
{
	CHECK(mem == (nvrm_mem *)&script.token);
	script.cpu_unmaps++;
	return (NVRM_OK);
}

static const char *
s_errmsg(const nvrm_client *cl)
{
	(void)cl;
	return ("the scripted client refused");
}

static void
s_client_close(nvrm_client *cl)
{
	(void)cl;
}

static const cuda_nvrm_api scripted = {
	.client_close = s_client_close, .client_errmsg = s_errmsg,
	.va_reserve = s_va_reserve, .va_release = s_va_release,
	.mem_alloc = s_mem_alloc,
	.device_memory_info = s_device_memory_info, .mem_free = s_mem_free,
	.mem_map_gpu = s_map_gpu, .mem_unmap_gpu = s_unmap_gpu,
	.mem_map_cpu = s_map_cpu, .mem_unmap_cpu = s_unmap_cpu
};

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
	CHECK_EQ(cuda_nvrm_test_destroy(context), CUDA_SUCCESS);
	return (t_done("vmm_nvrm_test"));
}
