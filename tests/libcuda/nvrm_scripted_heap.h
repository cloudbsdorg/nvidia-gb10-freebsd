/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NVRM_SCRIPTED_HEAP_H
#define CUDA_NVRM_SCRIPTED_HEAP_H

/* The RM heap fields are expressed in KiB. */
#define BYTES_PER_KIB ((size_t)1024)

static void
check_memory_heap(const cuda_nvrm_api *api)
{
	const uint64_t original_free = K.vram_free;
	const uint64_t original_monitor_free = K.mon_mem_free_kb;
	const uint64_t original_total = K.vram_heap;
	const uint64_t allocated_kib = original_total - original_free;
	cuda_nvrm_api old_api = *api;
	size_t free_bytes = 0, total_bytes = 0;

	/* The usable heap can differ from the advertised global memory. */
	K.vram_heap = original_free;
	K.vram_free = original_free - allocated_kib;
	K.mon_mem_free_kb = K.vram_free;
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_SUCCESS);
	CHECK_EQ(total_bytes, K.vram_heap * BYTES_PER_KIB);
	CHECK_EQ(free_bytes, K.vram_free * BYTES_PER_KIB);

	/* Another client returns the memory while this context is idle. */
	K.vram_free = K.vram_heap;
	K.mon_mem_free_kb = K.vram_free;
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_SUCCESS);
	CHECK_EQ(free_bytes, total_bytes);

	/* A malformed reply or a refused RM request must not publish values. */
	K.vram_free = original_total;
	K.mon_mem_free_kb = K.vram_free;
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_ERROR_UNKNOWN);
	CHECK_EQ(free_bytes, original_free * BYTES_PER_KIB);
	CHECK_EQ(total_bytes, original_free * BYTES_PER_KIB);
	K.fail_ctl_cmd = NV2080_CTRL_CMD_FB_GET_INFO_V2;
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(free_bytes, original_free * BYTES_PER_KIB);
	CHECK_EQ(total_bytes, original_free * BYTES_PER_KIB);
	K.fail_ctl_status = NV_OK;
	old_api.device_memory_info = NULL;
	cudaNvrmBindApi(&old_api);
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(free_bytes, original_free * BYTES_PER_KIB);
	CHECK_EQ(total_bytes, original_free * BYTES_PER_KIB);
	cudaNvrmBindApi(api);
	K.vram_heap = original_total;
	K.vram_free = original_free;
	K.mon_mem_free_kb = original_monitor_free;
}


enum scripted_page_count {
	SYSTEM_MANAGED_PAGES = 8192,
	SYSTEM_FREE_PAGES = 4096,
	SYSTEM_RESERVED_PAGES = 256,
};

static uint32_t shared_free_pages = SYSTEM_FREE_PAGES;
static int refuse_free_pages;

static int
scripted_heap_sysctl(const char *name, void *old, size_t *len)
{
	uint32_t value;

	if (strcmp(name, "vm.stats.vm.v_page_count") == 0)
		value = SYSTEM_MANAGED_PAGES;
	else if (strcmp(name, "vm.stats.vm.v_free_reserved") == 0)
		value = SYSTEM_RESERVED_PAGES;
	else if (strcmp(name, "vm.stats.vm.v_free_count") == 0) {
		if (refuse_free_pages)
			return (-1);
		value = shared_free_pages;
	} else
		return (mem_sys.sysctlbyname(name, old, len));
	if (*len != sizeof(value))
		return (-1);
	memcpy(old, &value, sizeof(value));
	return (0);
}

static void
check_system_memory_heap(void)
{
	CUcontext context = NULL;
	size_t page_bytes = (size_t)getpagesize();
	size_t free_bytes = 0, total_bytes = 0;

	CHECK_EQ(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(context), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_SUCCESS);
	CHECK_EQ(free_bytes, (SYSTEM_FREE_PAGES - SYSTEM_RESERVED_PAGES) *
	    page_bytes);
	CHECK_EQ(total_bytes, SYSTEM_MANAGED_PAGES * page_bytes);

	shared_free_pages = SYSTEM_RESERVED_PAGES;
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_SUCCESS);
	CHECK_EQ(free_bytes, 0);
	CHECK_EQ(total_bytes, SYSTEM_MANAGED_PAGES * page_bytes);
	shared_free_pages = 0;
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes), CUDA_SUCCESS);
	CHECK_EQ(free_bytes, 0);
	CHECK_EQ(total_bytes, SYSTEM_MANAGED_PAGES * page_bytes);

	refuse_free_pages = 1;
	free_bytes = page_bytes;
	CHECK_EQ(cuMemGetInfo(&free_bytes, &total_bytes),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(free_bytes, page_bytes);
	CHECK_EQ(total_bytes, SYSTEM_MANAGED_PAGES * page_bytes);
	CHECK_EQ(cuCtxDestroy(context), CUDA_SUCCESS);
}

#endif
