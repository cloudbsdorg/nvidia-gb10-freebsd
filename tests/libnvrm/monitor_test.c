/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * monitor_test.c - tests of the monitor: the core API, the fake provider
 * (the provider the registry holds for the tests) and the JSON output of
 * the monitor.  Every group has a control: a case that must fail, or an
 * expected-unavailable value, so a test that cannot fail is visible.
 */
#include <sys/types.h>
#include <sys/capsicum.h>
#include <sys/wait.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"
#include "nvrm_fake.h"
#include "t.h"
#include "monitor_check.h"

#include "fault_calloc.h"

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

static void
test_process_name(void)
{
	char name[NVRM_STR_MAX];

	/* the process of this test: the name comes from the OS, or it stays
	 * empty when the OS does not tell it */
	nvrm_monitor_process_name(getpid(), name, sizeof(name));
	CHECK(name[0] == '\0' || strlen(name) < sizeof(name));
	/* a process that does not exist: no name, no crash */
	nvrm_monitor_process_name(-1, name, sizeof(name));
	CHECK_STR(name, "");
	nvrm_monitor_process_name(0, name, sizeof(name));
	CHECK_STR(name, "");
	/* no buffer: refused, no crash */
	nvrm_monitor_process_name(getpid(), NULL, 0);
	nvrm_monitor_process_name(getpid(), name, 0);
}

/* A provider whose process list fails: an error, never an empty list, and
 * no JSON record is half written. */
static void
test_processes_provider_failure(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 99;
	int reason = NVRM_R_NONE;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;

	reset_env();
	setenv("NVRM_FAKE_FAIL", "processes", 1);
	ctx = must_enum("discrete");
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, &reason), NVRM_E_IO);
	CHECK_EQ(n, 0);
	CHECK_EQ(reason, NVRM_R_OS_CALL_FAILED);
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list,
	    NVRM_MONITOR_MAX_PROCESSES, &n, NULL), NVRM_E_IO);
	fp = open_memstream(&buf, &len);
	CHECK(fp != NULL);
	if (fp != NULL) {
		CHECK_EQ(nvrm_monitor_json_document(ctx, fp),
		    NVRM_MONITOR_JSON_PROVIDER);
		CHECK_EQ(nvrm_monitor_json_sample(ctx, fp, 1),
		    NVRM_MONITOR_JSON_PROVIDER);
		fclose(fp);
		CHECK_EQ(len, 0);
		free(buf);
	}
	nvrm_close(ctx);
	reset_env();
}

/* No GPU attached: an empty document, not a failure. */
static void
test_json_no_gpu(void)
{
	nvrm_ctx *ctx;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;

	reset_env();
	setenv("NVRM_FAKE_FAIL", "nogpu", 1);
	ctx = must_enum("discrete");
	fp = open_memstream(&buf, &len);
	CHECK(fp != NULL);
	if (fp != NULL) {
		CHECK_EQ(nvrm_monitor_json_document(ctx, fp), 0);
		fclose(fp);
		CHECK(buf != NULL && strstr(buf, "\"gpus\":[]") != NULL);
		free(buf);
	}
	nvrm_close(ctx);
	reset_env();
}

/* The statistics fail to read (here: no memory for the records). */
static void
test_json_no_memory(void)
{
	nvrm_ctx *ctx;
	FILE *fp = tmpfile();

	reset_env();
	ctx = must_enum("discrete");
	calloc_calls = 0;
	calloc_fail_at = 1;
	CHECK_EQ(nvrm_monitor_json_document(ctx, fp), -1);
	calloc_fail_at = 0;
	nvrm_close(ctx);
	if (fp != NULL)
		fclose(fp);
}

static int monitor_rc = NVRM_E_IO;

static int
failing_monitor(nvrm_gpu *g, nvrm_monitor_stats *out)
{
	(void)g;
	(void)out;
	return (monitor_rc);
}

/* A provider that has no monitor still gives a document (every value says
 * why it is not there); a provider whose monitor fails gives none. */
static void
test_json_provider_monitor(void)
{
	nvrm_backend_ops ops = nvrm_backend_fake_ops;
	nvrm_enum_opts o = { .backend = "monprov" };
	nvrm_ctx *ctx;
	FILE *fp;
	char err[200], *buf = NULL;
	size_t len = 0;

	reset_env();
	ops.name = "monprov";
	ops.gpu_monitor = NULL;
	ops.gpu_processes = NULL;
	nvrm_registry_reset();
	CHECK_EQ(nvrm_backend_register(&ops), NVRM_OK);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	fp = open_memstream(&buf, &len);
	if (ctx != NULL && fp != NULL) {
		CHECK_EQ(nvrm_monitor_json_document(ctx, fp), 0);
		fclose(fp);
		CHECK(len > 0);
		nvrm_close(ctx);
		free(buf);
	}
	nvrm_registry_reset();
	ops.gpu_monitor = failing_monitor;
	ops.gpu_processes = nvrm_backend_fake_ops.gpu_processes;
	CHECK_EQ(nvrm_backend_register(&ops), NVRM_OK);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	buf = NULL;
	len = 0;
	fp = open_memstream(&buf, &len);
	if (ctx != NULL && fp != NULL) {
		CHECK_EQ(nvrm_monitor_json_document(ctx, fp),
		    NVRM_MONITOR_JSON_PROVIDER);
		fclose(fp);
		CHECK_EQ(len, 0);
		free(buf);
	}
	/* an error of ours (no memory) is not the provider's: -1, not -2 */
	if (ctx != NULL) {
		FILE *np = tmpfile();

		monitor_rc = NVRM_E_NOMEM;
		CHECK_EQ(nvrm_monitor_json_document(ctx, np), -1);
		monitor_rc = NVRM_E_IO;
		if (np != NULL)
			fclose(np);
		nvrm_close(ctx);
	}
	nvrm_registry_reset();
	nvrm_registry_builtin();
}

/* The statistics of the fake provider fail: the same failure, from the
 * environment, that the tool tests drive. */
static void
test_fake_monitor_failure(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;

	reset_env();
	setenv("NVRM_FAKE_FAIL", "monitor", 1);
	ctx = must_enum("discrete");
	CHECK_EQ(nvrm_monitor_query(nvrm_device_get(ctx, 0), &st), NVRM_E_IO);
	nvrm_close(ctx);
	reset_env();
}

/* In capability mode neither procfs nor the process sysctl can be read, and
 * that is where gpu-smi lists the processes: the name must come from what
 * the library read when it enumerated.  The child enumerates, enters
 * capability mode and asks for its own name. */
static void
test_process_name_in_capability_mode(void)
{
	char name[NVRM_STR_MAX];
	nvrm_ctx *ctx;
	pid_t child;
	int status = -1;

	reset_env();
	fflush(stdout);
	child = fork();
	CHECK(child >= 0);
	if (child < 0)
		return;
	if (child == 0) {
		ctx = must_enum("discrete");
		if (cap_enter() != 0)
			_exit(2);
		nvrm_monitor_process_name(getpid(), name, sizeof(name));
		/* the name of this very test program */
		_exit(strcmp(name, "monitor_test") == 0 ? 0 : 1);
		(void)ctx;
	}
	CHECK(waitpid(child, &status, 0) == child);
	CHECK(WIFEXITED(status));
	CHECK_EQ(WEXITSTATUS(status), 0);
}

/* The name of a process, read from a file: the status file of a process
 * holds it.  The test writes one, so the reading is proved without the
 * procfs of the system. */
static void
test_process_name_file(void)
{
	char name[NVRM_STR_MAX];
	FILE *fp;
	char path[256];
	const char *tmp = getenv("TMPDIR");

	if (tmp == NULL || tmp[0] == '\0')
		tmp = ".";
	snprintf(path, sizeof(path), "%s/gpu-smi-monitor-test-status", tmp);

	fp = fopen(path, "w");
	CHECK(fp != NULL);
	if (fp == NULL)
		return;
	fprintf(fp, "process: 4242\n"
	    "parent: 1\n"
	    "state: R\n"
	    "name: gpu-demo\n"
	    "cmdline: gpu-demo --run\n");
	fclose(fp);

	CHECK_EQ(nvrm_monitor_process_name_from_file(path, name,
	    sizeof(name)), 0);
	CHECK_STR(name, "gpu-demo");
	/* a file that is not there: no name */
	CHECK_EQ(nvrm_monitor_process_name_from_file("/nonexistent/status",
	    name, sizeof(name)), -1);
	CHECK_STR(name, "");
	/* no path, no buffer: refused, no crash */
	CHECK_EQ(nvrm_monitor_process_name_from_file(NULL, name, sizeof(name)),
	    -1);
	CHECK_EQ(nvrm_monitor_process_name_from_file(path, NULL, 0), -1);
	CHECK_EQ(nvrm_monitor_process_name_from_file(path, name, 0), -1);
	unlink(path);

	/* a file without a name line: the name stays empty */
	fp = fopen(path, "w");
	CHECK(fp != NULL);
	if (fp == NULL)
		return;
	fprintf(fp, "process: 4242\nparent: 1\n");
	fclose(fp);
	CHECK_EQ(nvrm_monitor_process_name_from_file(path, name,
	    sizeof(name)), 0);
	CHECK_STR(name, "");
	unlink(path);

	/* a name after a tab */
	fp = fopen(path, "w");
	CHECK(fp != NULL);
	if (fp == NULL)
		return;
	fprintf(fp, "name:\tgpu-tab\n");
	fclose(fp);
	CHECK_EQ(nvrm_monitor_process_name_from_file(path, name,
	    sizeof(name)), 0);
	CHECK_STR(name, "gpu-tab");
	unlink(path);
}

/* ---- the JSON ---------------------------------------------------------- */

/* Enumerate a profile and open a memory stream for the JSON; NULL (and
 * the context closed) when the stream cannot be opened. */
static FILE *
begin_json(const char *profile, nvrm_ctx **ctx, char **buf, size_t *len)
{
	FILE *fp;

	reset_env();
	*ctx = must_enum(profile);
	fp = open_memstream(buf, len);
	CHECK(fp != NULL);
	if (fp == NULL)
		nvrm_close(*ctx);
	return (fp);
}

static void
test_json(void)
{
	nvrm_ctx *ctx;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;
	int rc;

	fp = begin_json("discrete", &ctx, &buf, &len);
	if (fp == NULL)
		return;
	rc = nvrm_monitor_json_document(ctx, fp);
	CHECK_EQ(rc, 0);
	fclose(fp);
	{
		static const char *const want[] = {
			"\"schema\":\"gpu-smi.v1\"",
			"\"schema_version_major\":1",
			"\"schema_version_minor\":0",
			"\"tool\":\"gpu-smi\"",
			"\"kind\":\"document\"",
			"\"backend\":\"fake\"",
			"\"utilization\":{\"graphics\":{",
			"\"memory\":{\"total\":{",
			"\"clocks\":{\"sm\":{",
			"\"power\":{\"draw\":{",
			"\"temperature\":{\"gpu\":{",
			"\"ecc\":{\"corrected\":{",
			"\"xid\":{\"last\":{",
			"\"performance\":{\"pstate\":{",
			"\"processes\":[{\"pid\":4242",
			"\"engine\":\"graphics\"",
			NULL
		};

		CHECK(has_all(buf, want));
	}
	free(buf);
	nvrm_close(ctx);
}

static void
test_json_unavailable(void)
{
	nvrm_ctx *ctx;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;

	fp = begin_json("sparse", &ctx, &buf, &len);
	if (fp == NULL)
		return;
	CHECK_EQ(nvrm_monitor_json_document(ctx, fp), 0);
	fclose(fp);
	/* a value that is not there says why */
	{
		static const char *const want[] = {
			"\"reason_id\":\"no_sample\"",
			"\"reason_id\":\"no_control\"",
			"\"available\":false",
			NULL
		};

		CHECK(has_all(buf, want));
	}
	free(buf);
	nvrm_close(ctx);
}

static void
test_json_records(void)
{
	nvrm_ctx *ctx;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;

	fp = begin_json("discrete", &ctx, &buf, &len);
	if (fp == NULL)
		return;
	CHECK_EQ(nvrm_monitor_json_header(ctx, fp), 0);
	CHECK_EQ(nvrm_monitor_json_sample(ctx, fp, 7), 0);
	CHECK_EQ(nvrm_monitor_json_end(1, fp), 0);
	CHECK_EQ(nvrm_monitor_json_error("rm_call_failed", "it failed", fp), 0);
	fclose(fp);
	{
		static const char *const want[] = {
			"\"kind\":\"header\"",
			"\"kind\":\"sample\"",
			"\"sequence\":7",
			"\"kind\":\"end\"",
			"\"count\":1",
			"\"kind\":\"error\"",
			"\"code\":\"rm_call_failed\"",
			NULL
		};

		CHECK(has_all(buf, want));
	}
	free(buf);
	nvrm_close(ctx);
}

/* The schema: it names the groups of the field table and the reasons. */
static void
test_json_schema(void)
{
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;
	unsigned i;

	fp = open_memstream(&buf, &len);
	CHECK(fp != NULL);
	if (fp == NULL)
		return;
	CHECK_EQ(nvrm_monitor_json_schema(fp), 0);
	fclose(fp);
	CHECK(strstr(buf, "\"$id\": \"urn:cloudbsd:nvrm:schema:gpu-smi.v1\"") !=
	    NULL);
	for (i = 0; i < nvrm_monitor_ngroups; i++)
		CHECK(strstr(buf, nvrm_monitor_group_names[i]) != NULL);
	{
		static const char *const want[] = {
			"\"reason_id\": { \"enum\": [",
			"\"no_sample\"",
			"\"no_control\"",
			NULL
		};

		CHECK(has_all(buf, want));
	}
	free(buf);
}

/* Two GPUs: the document holds both, with a comma between them. */
static void
test_json_two_gpus(void)
{
	nvrm_ctx *ctx;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;

	reset_env();
	setenv("NVRM_FAKE_PROFILE", "discrete,unified", 1);
	{
		nvrm_enum_opts o = { .backend = "fake" };
		int rc;

		rc = nvrm_enumerate(&ctx, &o, NULL, 0);
		CHECK_EQ(rc, NVRM_OK);
	}
	if (ctx == NULL)
		return;
	fp = open_memstream(&buf, &len);
	CHECK(fp != NULL);
	if (fp != NULL) {
		CHECK_EQ(nvrm_monitor_json_document(ctx, fp), 0);
		fclose(fp);
		CHECK(strstr(buf, "\"index\":0") != NULL);
		CHECK(strstr(buf, "\"index\":1") != NULL);
		free(buf);
	}
	nvrm_close(ctx);
}

/* A stream that cannot be written: the emitter says so. */
static void
test_json_write_error(void)
{
	nvrm_ctx *ctx;
	FILE *fp;

	reset_env();
	ctx = must_enum("discrete");
	fp = fopen("/dev/full", "w");
	CHECK(fp != NULL);
	if (fp != NULL) {
		CHECK_EQ(nvrm_monitor_json_document(ctx, fp), -1);
		CHECK_EQ(nvrm_monitor_json_header(ctx, fp), -1);
		CHECK_EQ(nvrm_monitor_json_sample(ctx, fp, 1), -1);
		CHECK_EQ(nvrm_monitor_json_end(1, fp), -1);
		CHECK_EQ(nvrm_monitor_json_error("rm_call_failed", "no", fp), -1);
		CHECK_EQ(nvrm_monitor_json_schema(fp), -1);
		fclose(fp);
	}
	/* a stream that was opened to read: the write fails at once */
	fp = fopen("/dev/null", "r");
	CHECK(fp != NULL);
	if (fp != NULL) {
		CHECK_EQ(nvrm_monitor_json_document(ctx, fp), -1);
		CHECK_EQ(nvrm_monitor_json_schema(fp), -1);
		fclose(fp);
	}
	nvrm_close(ctx);
}

/* A process on an engine the provider does not name: the JSON says
 * "unknown" rather than a wrong name. */
static void
test_json_unknown_engine(void)
{
	nvrm_ctx *ctx;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;

	reset_env();
	ctx = must_enum("discrete");
	nvrm_fake_inject_process_engine(99);
	fp = open_memstream(&buf, &len);
	CHECK(fp != NULL);
	if (fp != NULL) {
		CHECK_EQ(nvrm_monitor_json_document(ctx, fp), 0);
		fclose(fp);
		CHECK(strstr(buf, "\"engine\":\"unknown\"") != NULL);
		free(buf);
	}
	nvrm_fake_inject_clear();
	nvrm_close(ctx);
}

/* The fake's own descriptor is gone: every call to the driver fails. */
static void
test_fake_call_failed(void)
{
	nvrm_ctx *ctx;
	nvrm_monitor_stats st;
	nvrm_monitor_process list[NVRM_MONITOR_MAX_PROCESSES];
	unsigned n = 0;
	int reason = NVRM_R_NONE;
	unsigned i;

	reset_env();
	ctx = must_enum("discrete");
	close(nvrm_fake_fd());
	CHECK_EQ(nvrm_monitor_query(nvrm_device_get(ctx, 0), &st), NVRM_OK);
	for (i = 0; i < nvrm_monitor_nfields; i++) {
		const nvrm_u64 *v = (const nvrm_u64 *)((char *)&st +
		    nvrm_monitor_fields[i].offset);

		CHECK(!NVRM_HAVE(*v));
		CHECK_EQ(v->reason, NVRM_R_OS_CALL_FAILED);
	}
	CHECK_EQ(nvrm_monitor_processes(nvrm_device_get(ctx, 0), list, 1, &n,
	    &reason), NVRM_E_IO);
	CHECK_EQ(n, 0);
	nvrm_close(ctx);
}

/* ---- the table --------------------------------------------------------- */

static void
test_field_table(void)
{
	unsigned i, g;

	/* every group of the table is a group the emitter knows */
	for (i = 0; i < nvrm_monitor_nfields; i++) {
		int found = 0;

		for (g = 0; g < nvrm_monitor_ngroups; g++)
			if (strcmp(nvrm_monitor_fields[i].group,
			    nvrm_monitor_group_names[g]) == 0)
				found = 1;
		CHECK(found);
		CHECK(nvrm_monitor_fields[i].desc != NULL);
		CHECK(nvrm_monitor_fields[i].name != NULL);
	}
	/* the utilization group has one row per engine */
	{
		unsigned n = 0;

		for (i = 0; i < nvrm_monitor_nfields; i++)
			if (strcmp(nvrm_monitor_fields[i].group,
			    "utilization") == 0)
				n++;
		CHECK_EQ(n, NVRM_ENGINE__COUNT);
	}
}

#define MONITOR_TESTS(X, N)						\
	X("names", test_engine_names) \
	X("query", test_query_fake) \
	X("query", test_query_sparse) \
	X("check helpers", test_check_helpers) \
	X("has_all", test_has_all) \
	X("query", test_query_injected) \
	X("query", test_query_bad_args) \
	X("query", test_provider_without_monitor) \
	X("query", test_fake_call_failed) \
	X("processes", test_processes) \
	X("processes", test_processes_bounded) \
	X("processes", test_processes_none) \
	X("processes", test_process_name) \
	X("processes", test_process_name_file) \
	X("processes", test_process_name_in_capability_mode) \
	X("processes", test_processes_provider_failure) \
	X("json", test_json_no_memory) \
	X("json", test_json_no_gpu) \
	X("json", test_json_provider_monitor) \
	X("query", test_fake_monitor_failure) \
	X("json", test_json) \
	X("json", test_json_unavailable) \
	X("json", test_json_records) \
	X("json", test_json_schema) \
	X("json", test_json_two_gpus) \
	X("json", test_json_write_error) \
	X("json", test_json_unknown_engine) \
	X("table", test_field_table)

T_TABLE(tests, MONITOR_TESTS);

int
main(void)
{
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("monitor_test"));
}
