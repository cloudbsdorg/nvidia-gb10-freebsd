/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_monitor_test_values_cases.h - 14 test cases: values, no_sample, control_refused, ... of rm_monitor_test.  Included by rm_monitor_test.c, in order; not a file of its own.
 */

/* Make the next allocation fail: the sample buffer cannot be allocated. */
static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

#include "fixtures/scripted_rm.h"

static nvrm_ctx *
enum_rm(int *rc, char *err, size_t errlen)
{
	nvrm_enum_opts o = { .backend = "rm" };
	nvrm_ctx *ctx;

	*rc = nvrm_enumerate(&ctx, &o, err, errlen);
	return (ctx);
}

static nvrm_ctx *
must_enum(void)
{
	char err[300];
	int rc;
	nvrm_ctx *ctx = enum_rm(&rc, err, sizeof(err));

	CHECK_EQ(rc, NVRM_OK);
	if (ctx == NULL) {
		printf("fatal: enumerate: %s (kernel: %s)\n", err, K.badmsg);
		exit(1);
	}
	return (ctx);
}

static void
query(nvrm_ctx *ctx, nvrm_monitor_stats *st)
{
	memset(st, 0, sizeof(*st));
	CHECK_EQ(nvrm_monitor_query(nvrm_device_get(ctx, 0), st), NVRM_OK);
}

/* ---- the values -------------------------------------------------------- */

static void
test_values(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	/* volatile ECC counts the card reports: they must not be added to the
	 * exposed counters (every error would be counted twice) */
	K.mon_ecc_volatile = 7;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	/* the enumeration reads the free heap too (the device information's
	 * vram_free): count only what the monitor asks for */
	K.saw_fb_free = 0;
	query(ctx, &st);

	/* the newest sample of the ring, not the older one */
	CHECK(NVRM_HAVE(st.utilization[NVRM_ENGINE_GRAPHICS]));
	CHECK_EQ(st.utilization[NVRM_ENGINE_GRAPHICS].value, 25);
	CHECK_EQ(st.utilization[NVRM_ENGINE_GRAPHICS].source, NVRM_S_RM);
	CHECK_EQ(st.utilization[NVRM_ENGINE_MEMORY].value, 50);
	CHECK_EQ(st.utilization[NVRM_ENGINE_VIDEO_ENCODER].value, 0);
	CHECK_EQ(st.utilization[NVRM_ENGINE_VIDEO_DECODER].value, 25);

	/* the video memory: the total, the free heap and what is used */
	CHECK(NVRM_HAVE(st.memory_total));
	CHECK_EQ(st.memory_total.value, 16ULL * 1024 * 1024 * 1024);
	CHECK_EQ(st.memory_free.value, 12ULL * 1024 * 1024 * 1024);
	CHECK_EQ(st.memory_used.value, 4ULL * 1024 * 1024 * 1024);
	CHECK_EQ(st.memory_total.source, NVRM_S_RM);

	/* the ECC counters */
	CHECK(NVRM_HAVE(st.ecc_corrected));
	CHECK_EQ(st.ecc_corrected.value, 3);
	CHECK(NVRM_HAVE(st.ecc_uncorrected));
	CHECK_EQ(st.ecc_uncorrected.value, 0);
	CHECK_EQ(K.saw_ecc_volatile, 0);

	/* the performance state */
	CHECK(NVRM_HAVE(st.pstate));
	CHECK_EQ(st.pstate.value, 0);

	/* the controls the monitor sent */
	CHECK_EQ(K.saw_perfmon, 1);
	CHECK_EQ(K.saw_pstate, 1);
	CHECK_EQ(K.saw_ecc, 1);
	CHECK_EQ(K.saw_fb_total, 1);
	CHECK_EQ(K.saw_fb_free, 1);
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

static void
test_no_sample(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	K.mon_no_sample = 1;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	/* the ring is empty: the utilization says so, and the rest is there */
	CHECK(!NVRM_HAVE(st.utilization[NVRM_ENGINE_GRAPHICS]));
	CHECK_EQ(st.utilization[NVRM_ENGINE_GRAPHICS].reason, NVRM_R_NO_SAMPLE);
	CHECK(!NVRM_HAVE(st.utilization[NVRM_ENGINE_MEMORY]));
	CHECK_EQ(st.utilization[NVRM_ENGINE_MEMORY].reason, NVRM_R_NO_SAMPLE);
	CHECK(NVRM_HAVE(st.memory_total));
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

static void
test_control_refused(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2;
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	/* the RM says the control is not supported: the value says so too */
	CHECK(!NVRM_HAVE(st.utilization[NVRM_ENGINE_GRAPHICS]));
	CHECK_EQ(st.utilization[NVRM_ENGINE_GRAPHICS].reason,
	    NVRM_R_RM_UNSUPPORTED);
	/* the other controls still answer */
	CHECK(NVRM_HAVE(st.memory_total));
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

static void
test_control_failed(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_ECC_GET_CLIENT_EXPOSED_COUNTERS;
	K.fail_ctl_status = NV_ERR_GENERIC;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK(ecc_unavail_is(&st, NVRM_R_RM_FAILED));
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

static void
test_no_control(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	/* the clocks, the power and the temperature: no control reports them */
	CHECK(no_control_all(&st));
	/* the Xid errors: the OS layer counts them, not the RM */
	CHECK(!NVRM_HAVE(st.xid_last));
	CHECK_EQ(st.xid_last.reason, NVRM_R_OS_NOT_REPORTED);
	CHECK(!NVRM_HAVE(st.xid_count));
	CHECK_EQ(st.xid_count.reason, NVRM_R_OS_NOT_REPORTED);
	nvrm_close(ctx);
}

/* ---- the processes ----------------------------------------------------- */

static void
test_processes(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	int reason = NVRM_R_NONE;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	/* the processes come from the sample the monitor read */
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_OK);
	CHECK_EQ(n, 1);
	CHECK_EQ(reason, NVRM_R_NONE);
	CHECK_EQ(list[0].pid, 4242);
	/* the process was on three engines: the busiest one names it */
	CHECK_EQ(list[0].engine, NVRM_ENGINE_MEMORY);
	CHECK_EQ(list[0].utilization.value, 50);
	/* the process list reads the sample itself: the RM is asked once */
	CHECK_EQ(K.saw_perfmon, 1);
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

static void
test_processes_after_query(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	int reason = NVRM_R_NONE;
	nvrm_monitor_stats st;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_OK);
	CHECK_EQ(n, 1);
	CHECK_EQ(K.saw_perfmon, 1);
	nvrm_close(ctx);
}

static void
test_processes_bounded(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	int reason = NVRM_R_NONE;
	nvrm_monitor_stats st;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list, 1, &n,
	    &reason), NVRM_OK);
	CHECK_EQ(n, 1);
	CHECK_EQ(list[0].pid, 4242);
	nvrm_close(ctx);
}

/* A second process on the card: the list holds both. */
static void
test_two_processes(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	int reason = NVRM_R_NONE;
	nvrm_monitor_stats st;

	reset_kernel();
	K.mon_two_processes = 1;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_OK);
	CHECK_EQ(n, 2);
	CHECK_EQ(list[0].pid, 4242);
	CHECK_EQ(list[0].engine, NVRM_ENGINE_MEMORY);
	CHECK_EQ(list[0].utilization.value, 50);
	CHECK_EQ(list[1].pid, 4343);
	CHECK_EQ(list[1].engine, NVRM_ENGINE_VIDEO_DECODER);
	CHECK_EQ(list[1].utilization.value, 25);
	nvrm_close(ctx);
}

/* The memory control and the performance state control refuse. */
static void
test_control_refused_memory(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_FB_GET_INFO_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK(memory_unavail_is(&st, NVRM_R_RM_FAILED));
	nvrm_close(ctx);
}

static void
test_control_refused_pstate(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_PERF_GET_CURRENT_PSTATE;
	K.fail_ctl_status = NV_ERR_GENERIC;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK(!NVRM_HAVE(st.pstate));
	CHECK_EQ(st.pstate.reason, NVRM_R_RM_FAILED);
	nvrm_close(ctx);
}

/* The sample buffer cannot be allocated: the query fails. */
static void
test_no_memory(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_kernel();
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	fail_calloc_at(1);
	CHECK_EQ(nvrm_monitor_query(nvrm_device_get(ctx, 0), &st), NVRM_E_NOMEM);
	fail_calloc_at(0);
	nvrm_close(ctx);
}

/* The perfmon control fails: that is an error, not an empty list. */
static void
test_no_sample_no_process(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 99;
	int reason = NVRM_R_NONE;
	nvrm_monitor_stats st;

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	query(ctx, &st);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_E_IO);
	CHECK_EQ(n, 0);
	CHECK_EQ(reason, NVRM_R_RM_FAILED);
	/* the reason is optional there too */
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, NULL), NVRM_E_IO);
	nvrm_close(ctx);
}

/* The perfmon control is not supported: no process, and no failure. */
static void
test_processes_unsupported(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 99;
	int reason = NVRM_R_NONE;

	reset_kernel();
	K.fail_ctl_cmd = (int)NV2080_CTRL_CMD_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2;
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	nvrm_rm_set_sys(&scripted);
	ctx = must_enum();
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_OK);
	CHECK_EQ(n, 0);
	CHECK_EQ(reason, NVRM_R_RM_UNSUPPORTED);
	nvrm_close(ctx);
}
