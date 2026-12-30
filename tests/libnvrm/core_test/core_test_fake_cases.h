/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test_fake_cases.h - 6 test cases: fake_direct_profiles, fake_direct_queries, fake_direct, ... of core_test.  Included by core_test.c, in order; not a file of its own.
 */

/* the profile list: an unknown name, empty items, too many. */
static void
test_fake_direct_profiles(const nvrm_backend_ops *o)
{
	nvrm_backend *be;
	uint32_t ids[4];
	char err[100], long_err[160], big[4096];
	unsigned n;
	int i;

	/* profile list: unknown name, empty items, too many */
	setenv("NVRM_FAKE_PROFILE", "bogus", 1);
	CHECK_EQ(o->open(&be, long_err, sizeof(long_err)), NVRM_E_INVAL);
	CHECK(be == NULL &&
	    strstr(long_err, "unknown profile \"bogus\"") != NULL);
	/* the refusal lists every profile the table has (gb100 and altra
	 * included), as whole names between the separators */
	CHECK(nvrm_fake_profile_count() > 0);
	CHECK(nvrm_fake_profile_name(nvrm_fake_profile_count()) == NULL);
	for (n = 0; n < nvrm_fake_profile_count(); n++) {
		CHECK(strstr(long_err, nvrm_fake_profile_name(n)) != NULL);
		CHECK(strlen(nvrm_fake_profile_name(n)) <= 22);
	}
	/* the message fits the 160-byte message of a client whole: the last
	 * name of the table is the end of it, not cut */
	{
		const char *last = nvrm_fake_profile_name(
		    nvrm_fake_profile_count() - 1);
		size_t ll = strlen(last), el = strlen(long_err);

		CHECK(el < sizeof(long_err) - 1);
		CHECK(el >= ll && strcmp(long_err + el - ll, last) == 0);
	}
	/* a long wrong value is echoed cut, so that the names still end the message */
	{
		char bad[101];

		memset(bad, 'x', 100);
		bad[100] = '\0';
		setenv("NVRM_FAKE_PROFILE", bad, 1);
		CHECK_EQ(o->open(&be, long_err, sizeof(long_err)), NVRM_E_INVAL);
		CHECK(strstr(long_err, "altra") != NULL);
		setenv("NVRM_FAKE_PROFILE", "bogus", 1);
		CHECK_EQ(o->open(&be, long_err, sizeof(long_err)), NVRM_E_INVAL);
	}
	CHECK(strstr(long_err, "gb100") != NULL &&
	    strstr(long_err, "altra") != NULL);
	big[0] = '\0';
	for (i = 0; i < 33; i++)
		strcat(big, i ? ",discrete" : "discrete");
	setenv("NVRM_FAKE_PROFILE", big, 1);
	CHECK_EQ(o->open(&be, err, sizeof(err)), NVRM_E_INVAL);
	CHECK(strstr(err, "more than 32 GPUs") != NULL);
	big[0] = '\0';
	for (i = 0; i < 32; i++)
		strcat(big, i ? ",discrete" : "discrete");
	setenv("NVRM_FAKE_PROFILE", big, 1);
	CHECK_EQ(o->open(&be, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(o->list_gpus(be, ids, 4, &n, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(n, 4);			/* bounded by the caller's maximum */
	o->close(be);
}

/* the queries of one GPU, and what they say when the descriptor is gone. */
static void
test_fake_direct_queries(const nvrm_backend_ops *o)
{
	nvrm_backend *be;
	nvrm_gpu *g, *g2;
	uint32_t ids[4], cl[2];
	uint64_t v;
	char err[100], buf[64];
	nvrm_str rv;
	unsigned n;

	setenv("NVRM_FAKE_PROFILE", "", 1);	/* empty = the default */
	CHECK_EQ(o->open(&be, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(o->list_gpus(be, ids, 4, &n, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(n, 1);
	o->running_version(be, &rv);
	CHECK_STR(rv.value, NVRM_RM_VERSION);
	CHECK_EQ(o->gpu_open(be, ids[0], &g, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(o->gpu_open(be, ids[0], &g2, err, sizeof(err)), NVRM_OK);

	/* queries: the TPC argument is bounded, ids come from the listing */
	CHECK_EQ(o->gpu_u64(g, NVRM_P_TPC_MASK, 0, &v), 0);
	CHECK_EQ(v, 0x3f);
	CHECK_EQ(o->gpu_u64(g, NVRM_P_TPC_MASK, 32, &v), NVRM_R_RM_FAILED);
	CHECK_EQ(o->gpu_u64(g, NVRM_P_RM_GPU_ID, 0, &v), 0);
	CHECK_EQ(v, ids[0]);
	CHECK_EQ(o->gpu_str(g, NVRM_SP_UUID, buf, sizeof(buf)), 0);
	CHECK_STR(buf, "GPU-00000000-0000-4000-8000-0000000000a1");
	CHECK_EQ(o->gpu_str(g, NVRM_SP_VBIOS, buf, sizeof(buf)), 0);
	CHECK_STR(buf, "96.06.1e.00.4a");
	CHECK_EQ(o->gpu_str(g, NVRM_SP_GSP_FIRMWARE, buf, sizeof(buf)), 0);
	CHECK_STR(buf, "580.178.04");
	CHECK_EQ(o->gpu_str(g, (enum nvrm_sprop)-1, buf, sizeof(buf)),
	    NVRM_R_BACKEND_NONE);
	CHECK_EQ(o->gpu_str(g, NVRM_SP_COUNT, buf, sizeof(buf)),
	    NVRM_R_BACKEND_NONE);
	CHECK_EQ(o->gpu_classes(g, cl, 2, &n), 0);
	CHECK_EQ(n, 2);			/* truncated to the caller's room */

	/* the owned descriptor is gone: every query says the RM call failed */
	close(nvrm_fake_fd());
	CHECK_EQ(o->gpu_u64(g, NVRM_P_ARCHITECTURE, 0, &v),
	    NVRM_R_OS_CALL_FAILED);
	CHECK_EQ(o->gpu_str(g, NVRM_SP_UUID, buf, sizeof(buf)),
	    NVRM_R_OS_CALL_FAILED);
	CHECK_EQ(o->gpu_classes(g, cl, 2, &n), NVRM_R_OS_CALL_FAILED);
	o->gpu_close(g);
	o->gpu_close(g2);
	o->close(be);

	/* descriptor exhaustion: the pipe cannot be made */
	{
		struct rlimit rl, saved;
		int j;

		getrlimit(RLIMIT_NOFILE, &saved);
		rl = saved;
		j = dup(0);		/* the highest descriptor in use */
		close(j);
		rl.rlim_cur = (rlim_t)j;
		setrlimit(RLIMIT_NOFILE, &rl);
		CHECK_EQ(o->open(&be, err, sizeof(err)), NVRM_E_OPEN);
		CHECK(strstr(err, "pipe2") != NULL);
		setrlimit(RLIMIT_NOFILE, &saved);
	}
}

static void
test_fake_direct(void)
{
	const nvrm_backend_ops *o = &nvrm_backend_fake_ops;

	reset_env();
	/* an injected class list replaces the profile's, even a failing one */
	nvrm_registry_reset();
	nvrm_registry_builtin();
	{
		static const uint32_t some[] = { 7, 8, 9 };
		nvrm_ctx *c2;

		nvrm_fake_inject_classes(some, 3);
		c2 = must_enum("sparse");
		CHECK_EQ(info_of(c2, 0)->classes.count, 3);
		nvrm_close(c2);
		nvrm_fake_inject_clear();
	}

	test_fake_direct_profiles(o);
	test_fake_direct_queries(o);
	reset_env();
}

/* The schema of a field comes from its kind and its flag, not from its
 * name: a string field named "family" in another group is a string. */
static void
test_field_schema(void)
{
	nvrm_field f;

	memset(&f, 0, sizeof(f));
	f.group = "memory";
	f.name = "family";
	f.kind = NVRM_K_STR;
	CHECK_STR(nvrm_field_schema(&f), "text");
	f.chip_family = 1;
	CHECK_STR(nvrm_field_schema(&f), "chip_family");
	f.chip_family = 0;
	f.kind = NVRM_K_U64;
	CHECK_STR(nvrm_field_schema(&f), "u64");
	f.kind = NVRM_K_LIST;
	CHECK_STR(nvrm_field_schema(&f), "list");
	f.kind = NVRM_K_VERSION;
	CHECK_STR(nvrm_field_schema(&f), "version");
	/* the family of a GPU is the one field that is a chip family */
	CHECK_STR(nvrm_field_schema(&nvrm_fields[0]), "u64");
}

static void
test_public_versions(void)
{
	static const uint32_t built_for[] = { 580, 178, 4 };
	static const uint32_t library[] = { 2, 6, 0 };
	static const uint32_t symbols[] = { 2, 6 };
	static const uint32_t schema[] = { 2, 10 };
	nvrm_ctx *ctx;
	const nvrm_version *v;

	CHECK_EQ(NVRM_API_MAJOR, 2);
	CHECK_EQ(NVRM_API_MINOR, 6);
	t_check_version(nvrm_built_for_version(), NVRM_RM_VERSION, built_for, 3,
	    "");
	t_check_version(nvrm_library_version(), "2.6.0", library, 3, "");
	v = nvrm_symbol_version();
	t_check_version(v, "NVRM_2.6", symbols, 2, "");
	CHECK(v == nvrm_symbol_version());
	t_check_version(nvrm_schema_version(), "2.10", schema, 2, "");
	CHECK(nvrm_schema_version() == nvrm_schema_version());
	CHECK(nvrm_built_for_version() == nvrm_built_for_version());
	CHECK(nvrm_library_version() == nvrm_library_version());

	reset_env();
	ctx = must_enum("discrete");
	t_check_version(nvrm_driver_version(ctx), NVRM_RM_VERSION, built_for, 3,
	    "");
	t_check_version(nvrm_rm_api_version(ctx), NVRM_RM_VERSION, built_for, 3,
	    "");
	nvrm_close(ctx);
}

/* ---- JSON ---------------------------------------------------------------- */

static void test_json_versions_and_errors(nvrm_ctx *ctx);

static void
test_json(void)
{
	nvrm_ctx *ctx;
	FILE *fp;
	char *buf = NULL;
	size_t len = 0;
	nvrm_device *dev;

	reset_env();
	ctx = must_enum("discrete,sparse");
	fp = open_memstream(&buf, &len);
	CHECK_EQ(nvrm_json_document(ctx, fp), 0);
	CHECK_EQ(nvrm_json_header(ctx, fp), 0);
	CHECK_EQ(nvrm_json_device(nvrm_device_get(ctx, 0), fp), 0);
	CHECK_EQ(nvrm_json_end(2, fp), 0);
	CHECK_EQ(nvrm_json_error("code", "a \"quoted\" \\ line\nand \x01 ctl \x7f \xc3\xa9",
	    fp), 0);
	fflush(fp);
	CHECK(strstr(buf, "{,") == NULL && strstr(buf, ",,") == NULL &&
	    strstr(buf, ",}") == NULL && strstr(buf, "}\"") == NULL);
	CHECK(strstr(buf, "\"kind\":\"document\"") != NULL);
	CHECK(strstr(buf, "\"schema_minor\":10") != NULL);
	CHECK(strstr(buf, "\"built_for_rm_version\":\"580.178.04\"") != NULL);
	CHECK(strstr(buf, "\"running_rm_version\":{\"available\":true,"
	    "\"value\":\"580.178.04\",\"source\":\"os\"}") != NULL);
	CHECK(strstr(buf, "\"versions\":{\"driver\":{\"available\":true,"
	    "\"string\":\"580.178.04\",\"major\":580,\"minor\":178,"
	    "\"patch\":4,\"parts\":[580,178,4],\"source\":\"os\"},"
	    "\"rm_api\":") != NULL);
	CHECK(strstr(buf, "\"built_for\":{\"available\":true,"
	    "\"string\":\"580.178.04\",\"major\":580,\"minor\":178,"
	    "\"patch\":4,\"parts\":[580,178,4],\"source\":\"derived\"}") != NULL);
	CHECK(strstr(buf, "\"library\":{\"available\":true,"
	    "\"string\":\"2.6.0\",\"major\":2,\"minor\":6,\"patch\":0,"
	    "\"parts\":[2,6,0],\"source\":\"derived\"}") != NULL);
	CHECK(strstr(buf, "\"library_symbols\":{\"available\":true,"
	    "\"string\":\"NVRM_2.6\",\"major\":2,\"minor\":6,\"patch\":0,"
	    "\"parts\":[2,6],\"source\":\"derived\"}") != NULL);
	CHECK(strstr(buf, "\"schema\":{\"available\":true,\"string\":\"2.10\","
	    "\"major\":2,\"minor\":10,\"patch\":0,\"parts\":[2,10],"
	    "\"source\":\"derived\"}") != NULL);
	CHECK(strstr(buf, "\"pci_vendor\":{\"available\":true,\"value\":4318,"
	    "\"source\":\"os\"}") != NULL);
	CHECK(strstr(buf, "\"name\":\"dmabuf_export\",\"available\":true,"
	    "\"value\":true") != NULL);
	CHECK(strstr(buf, "\"classes\":{\"available\":true,\"value\":[") != NULL);
	CHECK(strstr(buf, "\"kind\":\"header\"") != NULL);
	CHECK(strstr(buf, "\"kind\":\"end\",\"count\":2") != NULL);
	CHECK(strstr(buf, "\\\"quoted\\\" \\\\ line\\nand \\u0001 ctl "
	    "\\u007f \\ufffd\\ufffd") != NULL);	/* not ASCII: U+FFFD, not mojibake */
	/* the unavailable shape, with the reason id and text */
	CHECK(strstr(buf, "\"available\":false,\"reason_id\":\"os_not_reported\","
	    "\"reason\":\"the OS layer does not report this value\"") != NULL);
	/* decorators are strings in an array */
	dev = nvrm_device_get(ctx, 0);
	dev->info.ndecorators = 2;
	dev->info.decorators[0] = "a\"b";
	dev->info.decorators[1] = "c";
	fclose(fp);
	free(buf);
	buf = NULL;
	fp = open_memstream(&buf, &len);
	nvrm_json_device(dev, fp);
	fflush(fp);
	CHECK(strstr(buf, "\"decorators\":[\"a\\\"b\",\"c\"]") != NULL);
	fclose(fp);
	free(buf);

	test_json_versions_and_errors(ctx);
}
