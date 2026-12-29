/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_test_engine_cases.h - 1 test cases: engine_info of rm_test.  Included by rm_test.c, in order; not a file of its own.
 */

/* The engine information, the names and the video memory: what the RM
 * answers for them. */
static void
test_engine_info(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	char err[300];
	int rc;

	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	i = info0(ctx);
	/* the marketing name of the GPU */
	CHECK_STR(i->device_name.value, "NVIDIA Test Graphics Adapter");
	CHECK(i->device_name.source == NVRM_S_RM);
	/* the engine limits */
	CHECK_EQ(i->max_warps_per_mp.value, 48);
	CHECK_EQ(i->mp_per_tpc.value, 2);
	/* the zcull information */
	CHECK_EQ(i->zcull_width_align_pixels.value, 64);
	CHECK_EQ(i->zcull_height_align_pixels.value, 32);
	CHECK_EQ(i->zcull_aliquot_total.value, 1024);
	CHECK_EQ(i->zcull_region_multiplier.value, 64);
	CHECK_EQ(i->zcull_region_header_bytes.value, 32);
	CHECK_EQ(i->zcull_subregion_header_bytes.value, 16);
	/* the cache line the OS layer reports */
	CHECK_EQ(i->nc_flush_granularity.value, 64);
	CHECK(i->nc_flush_granularity.source == NVRM_S_OS);
	/* the video memory */
	CHECK_EQ(i->vram_free.value, 12ULL << 30);
	CHECK_EQ(i->vram_used.value, 4ULL << 30);
	CHECK(i->vram_used.source == NVRM_S_DERIVED);
	nvrm_close(ctx);

	/* a cache line of zero: the page size is the safe answer */
	reset_kernel();
	K.fn_cache_line = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(info0(ctx)->nc_flush_granularity.value,
	    (uint64_t)getpagesize());
	nvrm_close(ctx);

	/* no cache line at all: the page size is the safe answer */
	reset_kernel();
	K.fn_cache_line = -1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(info0(ctx)->nc_flush_granularity.value,
	    (uint64_t)getpagesize());
	nvrm_close(ctx);

	/* the name control fails */
	reset_kernel();
	K.fail_name = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->device_name));
	CHECK_EQ(info0(ctx)->device_name.reason, NVRM_R_RM_UNSUPPORTED);
	nvrm_close(ctx);

	/* an empty name is not a name */
	reset_kernel();
	K.device_name = "";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->device_name));
	CHECK_EQ(info0(ctx)->device_name.reason, NVRM_R_RM_FAILED);
	nvrm_close(ctx);

	/* the zcull control fails */
	reset_kernel();
	K.fail_zcull = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->zcull_width_align_pixels));
	CHECK_EQ(info0(ctx)->zcull_width_align_pixels.reason,
	    NVRM_R_RM_UNSUPPORTED);
	CHECK(!NVRM_HAVE(info0(ctx)->zcull_subregion_header_bytes));
	nvrm_close(ctx);
}

int
main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	nvrm_rm_set_sys(&scripted);
	test_happy();
	test_pci_function();
	test_pci_function_parent();
	test_device_versions();
	test_versions();
	test_fork_close();
	test_version_closes_fd();
	test_open_failures();
	test_list_failures();
	test_gpu_failures();
	test_property_failures();
	test_alloc_and_real_calls();
	test_least_privilege();
	test_misc();
	test_running_reason_ids();
	test_engine_info();
	test_memory_info();
	test_system_memory_info();
	return (t_done("rm_test"));
}
