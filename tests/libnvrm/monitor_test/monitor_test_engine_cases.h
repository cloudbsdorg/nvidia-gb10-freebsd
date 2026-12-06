/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * monitor_test_engine_cases.h - 11 test cases: engine_names, query_fake, query_sparse, ... of monitor_test.  Included by monitor_test.c, in order; not a file of its own.
 */

/* 1 when every needle (a NULL-ended list) is in buf. */
static int
has_all(const char *buf, const char *const *needles)
{
	for (; *needles != NULL; needles++)
		if (strstr(buf, *needles) == NULL) {
			printf("missing in the JSON: %s\n", *needles);
			return (0);
		}
	return (1);
}

static void
reset_env(void)
{
	unsetenv("NVRM_BACKEND");
	unsetenv("NVRM_FAKE_PROFILE");
	unsetenv("NVRM_FAKE_FAIL");
	nvrm_fake_inject_clear();
}

static nvrm_ctx *
enum_profile(const char *profile, int *rc, char *err, size_t errlen)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_ctx *ctx;

	setenv("NVRM_FAKE_PROFILE", profile, 1);
	*rc = nvrm_enumerate(&ctx, &o, err, errlen);
	return (ctx);
}

static nvrm_ctx *
must_enum(const char *profile)
{
	char err[200];
	int rc;
	nvrm_ctx *ctx = enum_profile(profile, &rc, err, sizeof(err));

	CHECK_EQ(rc, NVRM_OK);
	if (ctx == NULL) {
		printf("fatal: enumerate(%s): %s\n", profile, err);
		exit(1);
	}
	return (ctx);
}

/* ---- the engine names -------------------------------------------------- */

static void
test_engine_names(void)
{
	CHECK_STR(nvrm_engine_name(NVRM_ENGINE_GRAPHICS), "graphics");
	CHECK_STR(nvrm_engine_name(NVRM_ENGINE_MEMORY), "memory");
	CHECK_STR(nvrm_engine_name(NVRM_ENGINE_VIDEO_ENCODER),
	    "video_encoder");
	CHECK_STR(nvrm_engine_name(NVRM_ENGINE_VIDEO_DECODER),
	    "video_decoder");
	/* out of range: no name, and no crash */
	CHECK(nvrm_engine_name(NVRM_ENGINE__COUNT) == NULL);
	CHECK(nvrm_engine_name(1000) == NULL);
}

/* ---- the query --------------------------------------------------------- */

static void
test_query_fake(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;
	int rc;

	reset_env();
	ctx = must_enum("discrete");
	memset(&st, 0xff, sizeof(st));
	rc = nvrm_monitor_query(nvrm_device_get(ctx, 0), &st);
	CHECK_EQ(rc, NVRM_OK);
	CHECK(NVRM_HAVE(st.utilization[NVRM_ENGINE_GRAPHICS]));
	CHECK_EQ(st.utilization[NVRM_ENGINE_GRAPHICS].value, 37);
	CHECK_EQ(st.utilization[NVRM_ENGINE_GRAPHICS].source, NVRM_S_RM);
	CHECK_EQ(st.utilization[NVRM_ENGINE_MEMORY].value, 12);
	CHECK_EQ(st.utilization[NVRM_ENGINE_VIDEO_ENCODER].value, 0);
	CHECK_EQ(st.utilization[NVRM_ENGINE_VIDEO_DECODER].value, 0);
	CHECK_EQ(st.memory_total.value, 17179869184ULL);
	CHECK_EQ(st.memory_used.value, 4294967296ULL);
	CHECK_EQ(st.memory_free.value, 12884901888ULL);
	CHECK_EQ(st.clock_sm.value, 2415);
	CHECK_EQ(st.clock_memory.value, 14001);
	CHECK_EQ(st.clock_video.value, 2100);
	CHECK_EQ(st.power_draw.value, 118000);
	CHECK_EQ(st.power_limit.value, 200000);
	CHECK_EQ(st.temperature_gpu.value, 47);
	CHECK_EQ(st.temperature_memory.value, 41);
	CHECK_EQ(st.ecc_corrected.value, 3);
	CHECK_EQ(st.pstate.value, 0);
	/* the fake stands in for the RM provider */
	CHECK_EQ(st.memory_total.source, NVRM_S_RM);
	nvrm_close(ctx);
}

static void
test_query_sparse(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;
	int rc;

	reset_env();
	ctx = must_enum("sparse");
	memset(&st, 0, sizeof(st));
	rc = nvrm_monitor_query(nvrm_device_get(ctx, 0), &st);
	CHECK_EQ(rc, NVRM_OK);
	/* no sample yet: the utilization says so */
	CHECK(!NVRM_HAVE(st.utilization[NVRM_ENGINE_GRAPHICS]));
	CHECK_EQ(st.utilization[NVRM_ENGINE_GRAPHICS].reason,
	    NVRM_R_NO_SAMPLE);
	CHECK(!NVRM_HAVE(st.utilization[NVRM_ENGINE_MEMORY]));
	CHECK_EQ(st.utilization[NVRM_ENGINE_MEMORY].reason, NVRM_R_NO_SAMPLE);
	/* no control for the clocks, the power and the temperature */
	CHECK(no_control_all(&st));
	/* what the profile has is still there */
	CHECK(NVRM_HAVE(st.memory_total));
	CHECK_EQ(st.memory_total.value, 17179869184ULL);
	nvrm_close(ctx);
}

/* The check helpers answer yes on a match and no on anything else. */
static void
test_check_helpers(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_env();
	ctx = must_enum("sparse");
	memset(&st, 0, sizeof(st));
	CHECK_EQ(nvrm_monitor_query(nvrm_device_get(ctx, 0), &st), NVRM_OK);
	/* positive: the sparse profile has no control, no sample */
	CHECK(no_control_all(&st));
	CHECK(unavail_is(&st.clock_sm, NVRM_R_NO_CONTROL));
	/* negative: the wrong reason, and a value that is there */
	CHECK(!unavail_is(&st.clock_sm, NVRM_R_NO_SAMPLE));
	CHECK(!unavail_is(&st.memory_total, NVRM_R_NO_CONTROL));
	CHECK(!memory_unavail_is(&st, NVRM_R_RM_FAILED));
	CHECK(!ecc_unavail_is(&st, NVRM_R_RM_FAILED));
	/* one value there makes the group answer no */
	st.clock_sm.reason = NVRM_R_NONE;
	CHECK(!no_control_all(&st));
	/* a group that is all unavailable answers yes */
	memset(&st, 0, sizeof(st));
	st.memory_total.reason = st.memory_used.reason =
	    st.memory_free.reason = NVRM_R_RM_FAILED;
	st.ecc_corrected.reason = st.ecc_uncorrected.reason = NVRM_R_RM_FAILED;
	CHECK(memory_unavail_is(&st, NVRM_R_RM_FAILED));
	CHECK(ecc_unavail_is(&st, NVRM_R_RM_FAILED));
	nvrm_close(ctx);
}

static void
test_has_all(void)
{
	static const char *const present[] = { "alpha", "gamma", NULL };
	static const char *const absent[] = { "alpha", "delta", NULL };
	static const char *const none[] = { NULL };

	/* positive: every needle is there, or there is none */
	CHECK(has_all("alpha beta gamma", present));
	CHECK(has_all("", none));
	/* negative: one needle missing is enough to answer no */
	CHECK(!has_all("alpha beta gamma", absent));
	CHECK(!has_all("", present));
}

static void
test_query_injected(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;
	int rc;

	reset_env();
	ctx = must_enum("discrete");
	/* the test seam: the profile has no sample and no controls */
	nvrm_fake_inject_monitor(NVRM_FAKE_MON_NO_SAMPLE |
	    NVRM_FAKE_MON_NO_CLOCKS | NVRM_FAKE_MON_NO_POWER |
	    NVRM_FAKE_MON_NO_TEMP);
	rc = nvrm_monitor_query(nvrm_device_get(ctx, 0), &st);
	CHECK_EQ(rc, NVRM_OK);
	CHECK_EQ(st.utilization[NVRM_ENGINE_GRAPHICS].reason,
	    NVRM_R_NO_SAMPLE);
	CHECK_EQ(st.clock_sm.reason, NVRM_R_NO_CONTROL);
	CHECK_EQ(st.power_draw.reason, NVRM_R_NO_CONTROL);
	CHECK_EQ(st.temperature_gpu.reason, NVRM_R_NO_CONTROL);
	nvrm_fake_inject_clear();
	nvrm_close(ctx);
}

static void
test_query_bad_args(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	int reason = NVRM_R_NONE;

	/* no device and no structure: refused, no crash */
	CHECK_EQ(nvrm_monitor_query(NULL, &st), NVRM_E_INVAL);
	{
		struct nvrm_device dev;

		/* a device without a context: refused, no crash */
		memset(&dev, 0, sizeof(dev));
		CHECK_EQ(nvrm_monitor_query(&dev, &st), NVRM_E_INVAL);
		CHECK_EQ(nvrm_monitor_processes(&dev, list, 1, &n, &reason),
		    NVRM_E_INVAL);
	}
	{
		struct nvrm_device dev;
		struct nvrm_ctx ctx;

		/* a device with a context that has no provider: refused */
		memset(&dev, 0, sizeof(dev));
		memset(&ctx, 0, sizeof(ctx));
		dev.ctx = &ctx;
		CHECK_EQ(nvrm_monitor_query(&dev, &st), NVRM_E_INVAL);
		CHECK_EQ(nvrm_monitor_processes(&dev, list, 1, &n, &reason),
		    NVRM_E_INVAL);
	}
	reset_env();
	ctx = must_enum("discrete");
	CHECK_EQ(nvrm_monitor_query(nvrm_device_get(ctx, 0), NULL),
	    NVRM_E_INVAL);
	/* the process list needs a device and a count */
	CHECK_EQ(nvrm_monitor_processes(NULL, list, 1, &n, &reason),
	    NVRM_E_INVAL);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list, 1, NULL,
	    &reason), NVRM_E_INVAL);
	/* a NULL list with room for entries: refused, not written through */
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), NULL, 4, &n,
	    &reason), NVRM_E_INVAL);
	CHECK_EQ(n, 0);
	/* the reason of the process list is optional */
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list, 1, &n,
	    NULL), NVRM_OK);
	CHECK_EQ(n, 1);
	nvrm_close(ctx);
}

/* A provider without a monitor: every value says the provider has none. */
static void
test_provider_without_monitor(void)
{
	nvrm_backend_ops ops = nvrm_backend_fake_ops;
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;
	char err[200];
	int rc;

	reset_env();
	ops.name = "nomon";
	ops.gpu_monitor = NULL;
	ops.gpu_processes = NULL;
	nvrm_registry_reset();
	CHECK_EQ(nvrm_backend_register(&ops), NVRM_OK);
	{
		nvrm_enum_opts o = { .backend = "nomon" };

		rc = nvrm_enumerate(&ctx, &o, err, sizeof(err));
	}
	CHECK_EQ(rc, NVRM_OK);
	if (ctx != NULL) {
		unsigned i;

		memset(&st, 0, sizeof(st));
		CHECK_EQ(nvrm_monitor_query(nvrm_device_get(ctx, 0), &st),
		    NVRM_E_NOTSUP);
		for (i = 0; i < nvrm_monitor_nfields; i++) {
			const nvrm_u64 *v = (const nvrm_u64 *)((char *)&st +
			    nvrm_monitor_fields[i].offset);

			CHECK(!NVRM_HAVE(*v));
			CHECK_EQ(v->reason, NVRM_R_BACKEND_NONE);
		}
		{
			unsigned n = 99;
			int reason = NVRM_R_NONE;

			CHECK_EQ(nvrm_monitor_processes(
			    nvrm_device_get(ctx, 0), NULL, 0, &n, &reason),
			    NVRM_E_NOTSUP);
			CHECK_EQ(n, 0);
			CHECK_EQ(reason, NVRM_R_BACKEND_NONE);
			/* the reason is optional there too */
			CHECK_EQ(nvrm_monitor_processes(
			    nvrm_device_get(ctx, 0), NULL, 0, &n, NULL),
			    NVRM_E_NOTSUP);
		}
		nvrm_close(ctx);
	}
	nvrm_registry_reset();
	nvrm_registry_builtin();
}

/* ---- the processes ----------------------------------------------------- */

static void
test_processes(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	int reason = NVRM_R_NONE;

	reset_env();
	ctx = must_enum("discrete");
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_OK);
	CHECK_EQ(n, 2);
	CHECK_EQ(reason, NVRM_R_NONE);
	CHECK_EQ(list[0].pid, 4242);
	CHECK_EQ(list[0].engine, NVRM_ENGINE_GRAPHICS);
	CHECK_EQ(list[0].utilization.value, 37);
	CHECK_EQ(list[1].pid, 4343);
	CHECK_EQ(list[1].engine, NVRM_ENGINE_MEMORY);
	CHECK_EQ(list[1].utilization.value, 12);
	nvrm_close(ctx);
}

static void
test_processes_bounded(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	int reason = NVRM_R_NONE;

	reset_env();
	ctx = must_enum("discrete");
	/* the list the caller offers bounds the answer */
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list, 1, &n,
	    &reason), NVRM_OK);
	CHECK_EQ(n, 1);
	CHECK_EQ(list[0].pid, 4242);
	nvrm_close(ctx);
}

static void
test_processes_none(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 99;
	int reason = NVRM_R_NONE;

	reset_env();
	ctx = must_enum("unified");
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_OK);
	CHECK_EQ(n, 0);
	nvrm_close(ctx);
}
