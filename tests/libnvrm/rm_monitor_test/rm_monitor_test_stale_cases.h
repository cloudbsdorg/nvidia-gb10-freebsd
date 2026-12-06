/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_monitor_test_stale_cases.h - 8 test cases: stale_cache_failed, stale_cache_empty, processes_null_list, ... of rm_monitor_test.  Included by rm_monitor_test.c, in order; not a file of its own.
 */

/* A failed reading must not leave the sample of the reading before it: the
 * processes of the card would contradict the utilization. */
static void
test_stale_cache_failed(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 99;
	int reason = NVRM_R_NONE;
	nvrm_monitor_stats st;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK(NVRM_HAVE(st.utilization[NVRM_ENGINE_GRAPHICS]));
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	query(ctx, &st);
	CHECK(!NVRM_HAVE(st.utilization[NVRM_ENGINE_GRAPHICS]));
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_E_IO);
	CHECK_EQ(n, 0);
	nvrm_close(ctx);
}

/* An empty ring after a good reading: no process either. */
static void
test_stale_cache_empty(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 99;
	int reason = NVRM_R_NONE;
	nvrm_monitor_stats st;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	K.mon_no_sample = 1;
	query(ctx, &st);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_OK);
	CHECK_EQ(n, 0);
	CHECK_EQ(reason, NVRM_R_NO_SAMPLE);
	nvrm_close(ctx);
}

/* A NULL list with room for entries: refused, not written through. */
static void
test_processes_null_list(void)
{
	nvrm_ctx *ctx;
	unsigned n = 99;
	int reason = NVRM_R_NONE;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), NULL, 4, &n,
	    &reason), NVRM_E_INVAL);
	CHECK_EQ(n, 0);
	/* a NULL list with no room is a count query: fine */
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), NULL, 0, &n,
	    &reason), NVRM_OK);
	nvrm_close(ctx);
}

/* The processes read fails to allocate: the error comes back. */
static void
test_processes_no_memory(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 99;
	int reason = NVRM_R_NONE;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	fail_calloc_at(1);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_E_NOMEM);
	fail_calloc_at(0);
	nvrm_close(ctx);
}

/* The controls the RM does not support: the value says so. */
static void
test_control_not_supported(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_FB_GET_INFO_V2;
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK_EQ(st.memory_total.reason, NVRM_R_RM_UNSUPPORTED);
	CHECK_EQ(st.memory_used.reason, NVRM_R_RM_UNSUPPORTED);
	CHECK_EQ(st.memory_free.reason, NVRM_R_RM_UNSUPPORTED);
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_ECC_GET_CLIENT_EXPOSED_COUNTERS;
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK_EQ(st.ecc_corrected.reason, NVRM_R_RM_UNSUPPORTED);
	CHECK_EQ(st.ecc_uncorrected.reason, NVRM_R_RM_UNSUPPORTED);
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_PERF_GET_CURRENT_PSTATE;
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK_EQ(st.pstate.reason, NVRM_R_RM_UNSUPPORTED);
	nvrm_close(ctx);
}

/* The free heap is bigger than the total: the numbers contradict each other,
 * so the memory values say so and no used memory is invented. */
static void
test_memory_more_free_than_total(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	K.mon_mem_total_kb = 1024;
	K.mon_mem_free_kb = 4096;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK(memory_unavail_is(&st, NVRM_R_VALUE_UNUSABLE));
	nvrm_close(ctx);
}

/* The ring is empty: there is no process either. */
static void
test_no_sample_no_process_list(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 99;
	int reason = NVRM_R_NONE;

	reset_kernel();
	K.mon_no_sample = 1;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_OK);
	CHECK_EQ(n, 0);
	CHECK_EQ(reason, NVRM_R_NO_SAMPLE);
	nvrm_close(ctx);
}

/* The reason of the process list is optional. */
static void
test_processes_no_reason(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	nvrm_monitor_stats st;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, NULL), NVRM_OK);
	CHECK_EQ(n, 1);
	nvrm_close(ctx);
}

int
main(void)
{
	nvrm_rm_set_sys(&scripted);
	test_values();
	test_no_sample();
	test_control_refused();
	test_control_failed();
	test_no_control();
	test_processes();
	test_processes_after_query();
	test_processes_bounded();
	test_control_refused_memory();
	test_control_refused_pstate();
	test_no_memory();
	test_no_sample_no_process();
	test_control_not_supported();
	test_processes_unsupported();
	test_stale_cache_failed();
	test_stale_cache_empty();
	test_processes_null_list();
	test_processes_no_memory();
	test_memory_more_free_than_total();
	test_no_sample_no_process_list();
	test_processes_no_reason();
	test_two_processes();
	nvrm_rm_set_sys(NULL);
	return (t_done("rm_monitor_test"));
}
