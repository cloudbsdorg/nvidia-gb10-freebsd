/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * monitor_test_json_cases.h - 8 test cases: json_unavailable, json_records, json_schema, ... of monitor_test.  Included by monitor_test.c, in order; not a file of its own.
 */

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
