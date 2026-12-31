/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test_json_cases.h - 3 test cases: json_versions_and_errors, registry_threads, boot_select of core_test.  Included by core_test.c, in order; not a file of its own.
 */

static void
test_json_versions_and_errors(nvrm_ctx *ctx)
{
	FILE *fp, *ro, *dn;
	char *buf = NULL;
	size_t len = 0;
	pid_t pid;
	int st;

	/* A suffix is optional, and an unavailable version keeps its raw string
	 * and reason while omitting every numeric part. */
	CHECK_EQ(nvrm_version_parse("580.178.04-rc1", 10, &ctx->rm_api), 0);
	buf = NULL;
	len = 0;
	fp = open_memstream(&buf, &len);
	CHECK_EQ(nvrm_json_header(ctx, fp), 0);
	fflush(fp);
	CHECK(strstr(buf, "\"rm_api\":{\"available\":true,"
	    "\"string\":\"580.178.04-rc1\",\"major\":580,\"minor\":178,"
	    "\"patch\":4,\"parts\":[580,178,4],\"suffix\":\"-rc1\","
	    "\"source\":\"rm\"}") != NULL);
	fclose(fp);
	free(buf);
	ctx->driver.available = 0;
	strcpy(ctx->driver.string, "N/A");
	ctx->driver.nparts = 0;
	ctx->driver.reason = "version_unparsed";
	buf = NULL;
	len = 0;
	fp = open_memstream(&buf, &len);
	CHECK_EQ(nvrm_json_header(ctx, fp), 0);
	fflush(fp);
	CHECK(strstr(buf, "\"driver\":{\"available\":false,\"string\":\"N/A\","
	    "\"reason_id\":\"version_unparsed\",\"reason\":\"the version string "
	    "has no readable numeric scheme\",\"source\":\"os\"}") != NULL);
	fclose(fp);
	free(buf);

	/* An unknown stored reason id is a programming error, not version_unparsed. */
	ctx->driver.reason = "os_call_faild";
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		signal(SIGABRT, abort_handler);
		fp = open_memstream(&buf, &len);
		if (fp == NULL)
			_exit(2);
		(void)nvrm_json_header(ctx, fp);
		_exit(1);
	}
	CHECK(pid > 0);
	waitpid(pid, &st, 0);
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 77);
	ctx->driver.reason = nvrm_reason_id(NVRM_R_VERSION_UNPARSED);
	buf = NULL;
	len = 0;

	/* a stream that fails: the error is reported, not lost */
	ro = fopen("/dev/null", "r");		/* writes fail, flush is fine */
	CHECK_EQ(nvrm_json_end(0, ro), -1);
	CHECK_EQ(nvrm_json_schema(ro), -1);
	fclose(ro);
	dn = fopen("/dev/full", "w");		/* the flush itself fails */
	if (dn != NULL) {
		CHECK_EQ(nvrm_json_end(0, dn), -1);
		CHECK_EQ(nvrm_json_schema(dn), -1);
		fclose(dn);
	}
	/* the schema is valid-looking and names itself */
	buf = NULL;
	fp = open_memstream(&buf, &len);
	CHECK_EQ(nvrm_json_schema(fp), 0);
	fflush(fp);
	CHECK(strstr(buf, "urn:cloudbsd:nvrm:schema:nvrm-info/2") != NULL);
	CHECK(strstr(buf, "major version 2, minor 10") != NULL);
	CHECK(strstr(buf, "\"version\": {") != NULL);
	CHECK(strstr(buf, "\"versions\": {") != NULL);
	CHECK(strstr(buf, "\"library_symbols\": { \"$ref\": "
	    "\"#/$defs/version\" }") != NULL);
	CHECK(strstr(buf, "\"version_unparsed\"") != NULL);
	CHECK(strstr(buf, "\"sm_count\"") != NULL);
	CHECK(strstr(buf, "\"capability\"") != NULL);
	fclose(fp);
	free(buf);
	nvrm_close(ctx);
}

/* ---- threads: the lazy registry is filled once ---------------------------- */

static pthread_barrier_t race_bar;
static const nvrm_backend_ops *race_got[8];

static volatile int race_paused;

static void
race_pause(void)
{
	race_paused++;
	usleep(20000);	/* the first thread sits in the middle of registering */
}

static void *
race_thread(void *arg)
{
	pthread_barrier_wait(&race_bar);
	race_got[(uintptr_t)arg] = nvrm_backend_select("fake");
	return (NULL);
}

/* Must run before anything else selects a backend: the registry is lazy and
 * process wide, so the race happens once.  It runs in a child process, with
 * the registry still pristine (the child's profile is merged by %p). */
static void
test_registry_threads(void)
{
	pthread_t th[8];
	unsigned k;
	pid_t pid;
	int st, bad;

	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		bad = 0;
		nvrm_registry_pause_hook = race_pause;
		bad += pthread_barrier_init(&race_bar, NULL, 8) != 0;
		for (k = 0; k < 8; k++)
			bad += pthread_create(&th[k], NULL, race_thread,
			    (void *)(uintptr_t)k) != 0;
		for (k = 0; k < 8; k++)
			pthread_join(th[k], NULL);
		for (k = 0; k < 8; k++)
			bad += race_got[k] != &nvrm_backend_fake_ops;
		/* the precondition, as a check: the registry was pristine (the
		 * pause ran) and the registration ran once, not once per thread */
		if (race_paused != 1)
			printf("FAIL threads: the registration ran %d times, "
			    "want 1 (a registry that was not pristine, or a "
			    "race)\n", race_paused);
		bad += race_paused != 1;
		/* exactly the two built-in providers, however many raced */
		if (nvrm_registry_count() != 2)
			printf("FAIL threads: %u providers registered, want 2\n",
			    nvrm_registry_count());
		bad += nvrm_registry_count() != 2;
		exit(bad == 0 ? 0 : 1);
	}
	CHECK(pid > 0);
	CHECK(waitpid(pid, &st, 0) == pid);
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void
test_boot_select(void)
{
	reset_env();
	/* the first selection registers the built-in providers by itself */
	CHECK(nvrm_backend_select("fake") == &nvrm_backend_fake_ops);
	CHECK(nvrm_backend_select("rm") == &nvrm_backend_rm_ops);
}

#define CORE_TESTS(X, N)						\
	N("threads", test_registry_threads, \
	    "it needs a registry no other test has touched") \
	N("boot", test_boot_select, \
	    "the registry is lazy: it fills on the first selection") \
	X("registry", test_registry) \
	X("enumerate", test_enumerate) \
	X("model", test_model_discrete) \
	X("model", test_page_sizes_are_rm_sizes) \
	X("model", test_model_unified) \
	X("model", test_model_altra) \
	X("model", test_model_unknown_and_sparse) \
	X("model", test_device_rm_instance) \
	X("model", test_device_versions) \
	X("model", test_model_injections) \
	X("model", test_model_engine) \
	X("model", test_compute_capability_table) \
	X("model", test_family_names) \
	X("model", test_chipset_and_capability) \
	X("model", test_family_match) \
	X("model", test_capability_by_sm_version) \
	X("model", test_row_kept_when_sm_differs) \
	X("model", test_sm_version_rows_agree) \
	X("model", test_sm_version_provenance) \
	X("decorators", test_decorators) \
	X("abi", test_abi_1_0_layout) \
	X("names", test_names_and_fields) \
	X("names", test_field_table) \
	X("names", test_accessors_refresh_json_table) \
	X("names", test_field_reason_and_masks) \
	X("cap", test_cap_helper) \
	X("cap", test_library_capabilities) \
	X("fake", test_fake_direct) \
	X("fake", test_fake_open_refusals) \
	X("version", test_public_versions) \
	X("json", test_field_schema) \
	X("json", test_json)

T_TABLE(tests, CORE_TESTS);

int
main(int argc, char **argv)
{
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("core_test"));
}
