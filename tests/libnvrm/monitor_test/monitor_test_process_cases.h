/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * monitor_test_process_cases.h - 9 test cases: process_name, processes_provider_failure, json_no_gpu, ... of monitor_test.  Included by monitor_test.c, in order; not a file of its own.
 */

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
