/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * vmm_nvrm_script.h - the scripted libnvrm of vmm_nvrm_test.c: the calls of
 * the client the backend makes, counted, with a failure for each that a test
 * switches on.  Included by that test only.
 */
#ifndef VMM_NVRM_SCRIPT_H_
#define VMM_NVRM_SCRIPT_H_

/* The addresses the scripted client hands out, and the memory it makes. */
#define SCRIPT_VA_BASE	0x200000000ULL
/* The mapping of the tests: where, from where in the memory, how long. */
#define MAP_VA		0x400000ULL
#define MAP_OFFSET	0x200000ULL
#define MAP_BYTES	0x400000ULL
#define GRANULARITY	((size_t)2 << 20)
/* The scripted device has room for the successful VMM allocations. */
#define SCRIPT_HEAP_BYTES (4 * GRANULARITY)
/* The memory objects the client can hold at once, each with its own token. */
#define SCRIPT_MEMS	80

/* One memory object of the scripted client: live from its allocation to its
 * free, and mapped for the GPU between a map and an unmap that was taken. */
struct script_mem {
	int live;
	int gpu_mapped;
	uint64_t bytes;
};
static struct script_mem mems[SCRIPT_MEMS];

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
	uint64_t live_bytes, made_bytes;
	unsigned live_objects, freed_mapped;
	unsigned info_calls, info_fail_at;	/* the nth info call fails */
	int token;
} script;

static struct script_mem *
s_mem_of(const nvrm_mem *mem)
{
	struct script_mem *m = (struct script_mem *)(uintptr_t)mem;

	CHECK(m >= &mems[0] && m < &mems[SCRIPT_MEMS] && m->live);
	return (m);
}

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
	for (struct script_mem *m = mems; m < &mems[SCRIPT_MEMS]; m++) {
		if (m->live)
			continue;
		m->live = 1;
		m->gpu_mapped = 0;
		m->bytes = p->bytes;
		script.live_bytes += p->bytes;
		script.live_objects++;
		script.made_bytes = p->bytes;
		*memp = (nvrm_mem *)m;
		return (NVRM_OK);
	}
	CHECK(0);
	return (NVRM_E_NOMEM);
}

static void
s_mem_free(nvrm_mem *mem)
{
	struct script_mem *m = s_mem_of(mem);

	script.frees++;
	if (m->gpu_mapped)
		script.freed_mapped++;
	script.live_bytes -= m->bytes;
	script.live_objects--;
	m->live = 0;
}

static int
s_mem_info_get(const nvrm_mem *mem, nvrm_mem_info *info)
{
	struct script_mem *m = s_mem_of(mem);

	script.info_calls++;
	if (script.info_fail_at != 0 && script.info_calls == script.info_fail_at)
		return (NVRM_E_INVAL);
	info->bytes = m->bytes;
	info->page_size = GRANULARITY;
	return (NVRM_OK);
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
	struct script_mem *m = s_mem_of(mem);

	script.maps++;
	script.map_params = *p;
	if (script.fail_map_once != 0) {
		int rc = script.fail_map_once;

		script.fail_map_once = 0;
		return (rc);
	}
	if (script.fail_map == 0)
		m->gpu_mapped = 1;
	return (script.fail_map);
}

static int
s_unmap_gpu(nvrm_mem *mem, uint64_t va)
{
	struct script_mem *m = s_mem_of(mem);

	script.unmaps++;
	script.unmapped_va = va;
	if (script.fail_unmap == 0)
		m->gpu_mapped = 0;
	return (script.fail_unmap);
}

/* The CPU view of the memory: the copies of the library go through it. */
static int
s_map_cpu(nvrm_mem *mem, unsigned prot, void **addr)
{
	(void)s_mem_of(mem);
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
	(void)s_mem_of(mem);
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
	.mem_alloc = s_mem_alloc, .mem_info_get = s_mem_info_get,
	.device_memory_info = s_device_memory_info, .mem_free = s_mem_free,
	.mem_map_gpu = s_map_gpu, .mem_unmap_gpu = s_unmap_gpu,
	.mem_map_cpu = s_map_cpu, .mem_unmap_cpu = s_unmap_cpu
};

#endif
