/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#define TEST_BYTES_PER_KIB UINT64_C(1024)

static void
test_memory_info(void)
{
	const nvrm_enum_opts options = { .backend = "fake" };
	nvrm_ctx *ctx;
	nvrm_device *dev;
	uint64_t free_bytes, total_bytes;
	char err[300];
	int rc;

	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	dev = nvrm_device_get(ctx, 0);
	CHECK_EQ(nvrm_device_memory_info(NULL, &free_bytes, &total_bytes),
	    NVRM_E_INVAL);
	CHECK_EQ(nvrm_device_memory_info(dev, NULL, &total_bytes), NVRM_E_INVAL);
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, NULL), NVRM_E_INVAL);

	K.mon_mem_free_kb = 0;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_OK);
	CHECK_EQ(free_bytes, K.vram_free * TEST_BYTES_PER_KIB);
	CHECK_EQ(total_bytes, K.vram_heap * TEST_BYTES_PER_KIB);
	K.vram_free = K.vram_heap + 1;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_E_IO);
	K.vram_heap = 0;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_E_IO);

	K.fail_ctl_cmd = NV2080_CTRL_CMD_FB_GET_INFO_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_E_IO);
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes),
	    NVRM_E_NOTSUP);
	nvrm_close(ctx);

	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	dev = nvrm_device_get(ctx, 0);
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes),
	    NVRM_E_NOTSUP);
	nvrm_close(ctx);

	CHECK_EQ(nvrm_enumerate(&ctx, &options, err, sizeof(err)), NVRM_OK);
	dev = nvrm_device_get(ctx, 0);
	CHECK(dev != NULL);
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes),
	    NVRM_E_NOTSUP);
	nvrm_close(ctx);
}

static const char *const heap_sysctls[] = {
	"vm.stats.vm.v_page_count",
	"vm.stats.vm.v_free_count",
	"vm.stats.vm.v_free_reserved",
};

enum heap_stat { MANAGED_PAGES, FREE_PAGES, RESERVED_PAGES };

static uint32_t heap_page_count[] = {
	[MANAGED_PAGES] = 8,
	[FREE_PAGES] = 4,
	[RESERVED_PAGES] = 2,
};
static const char *missing_heap_sysctl;
static bool malformed_heap_sysctl;

static int
heap_sysctl(const char *name, void *old, size_t *len)
{
	size_t i;

	for (i = 0; i < nitems(heap_sysctls); i++)
		if (strcmp(name, heap_sysctls[i]) == 0) {
			if (missing_heap_sysctl == heap_sysctls[i])
				return (-1);
			*len = sizeof(heap_page_count[i]);
			if (malformed_heap_sysctl)
				*len = 0;
			memcpy(old, &heap_page_count[i], *len);
			return (0);
		}
	return (k_sysctl(name, old, len));
}

static void
test_system_memory_info(void)
{
	nvrm_rm_sys heap_script = scripted;
	uint64_t free_bytes, total_bytes, page_bytes = getpagesize();
	nvrm_ctx *ctx;
	nvrm_device *dev;
	char err[300];
	int rc;
	size_t i;

	reset_kernel();
	K.vram_size = 0;
	heap_script.sysctlbyname = heap_sysctl;
	nvrm_rm_set_sys(&heap_script);
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	dev = nvrm_device_get(ctx, 0);
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_OK);
	CHECK_EQ(total_bytes, heap_page_count[MANAGED_PAGES] * page_bytes);
	CHECK_EQ(free_bytes, (heap_page_count[FREE_PAGES] -
	    heap_page_count[RESERVED_PAGES]) * page_bytes);
	for (i = 0; i < nitems(heap_sysctls); i++) {
		missing_heap_sysctl = heap_sysctls[i];
		CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes),
		    NVRM_E_NOTSUP);
	}
	missing_heap_sysctl = NULL;
	malformed_heap_sysctl = true;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes),
	    NVRM_E_NOTSUP);
	malformed_heap_sysctl = false;
	heap_page_count[FREE_PAGES] = heap_page_count[RESERVED_PAGES];
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_OK);
	CHECK_EQ(free_bytes, 0);
	heap_page_count[FREE_PAGES] = heap_page_count[MANAGED_PAGES] + 1;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_E_IO);
	heap_page_count[FREE_PAGES] = 0;
	heap_page_count[RESERVED_PAGES] = heap_page_count[MANAGED_PAGES] + 1;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_E_IO);
	heap_page_count[MANAGED_PAGES] = 0;
	CHECK_EQ(nvrm_device_memory_info(dev, &free_bytes, &total_bytes), NVRM_E_IO);
	nvrm_close(ctx);
	nvrm_rm_set_sys(&scripted);
}
