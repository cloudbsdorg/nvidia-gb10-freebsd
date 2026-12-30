/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test_field_cases.h - 5 test cases: field_table, accessors_refresh_json_table, field_reason_and_masks, ... of core_test.  Included by core_test.c, in order; not a file of its own.
 */

static void
test_field_table(void)
{
	unsigned i;

	/* the field table covers each kind and group exactly as declared */
	CHECK(nvrm_nfields >= 30);
	CHECK_EQ(nvrm_ngroups, 4);
	for (i = 0; i < nvrm_nfields; i++)
		CHECK(nvrm_fields[i].offset < sizeof(nvrm_device_info));
	/* every member of nvrm_device_info before the capabilities has exactly
	 * one table row: the rows tile [0, offsetof(caps)) with no gap and no
	 * overlap, so a new member without a row is caught here */
	{
		size_t pos = 0, sz = 0;
		unsigned j, found, rows = 0, appended = 0;

		while (pos < offsetof(nvrm_device_info, caps)) {
			found = 0;
			sz = sizeof(nvrm_u64);		/* progress on a gap */
			for (j = 0; j < nvrm_nfields; j++) {
				if (nvrm_fields[j].offset != pos)
					continue;
				found++;
				sz = nvrm_fields[j].kind == NVRM_K_U64 ?
				    sizeof(nvrm_u64) :
				    nvrm_fields[j].kind == NVRM_K_STR ?
				    sizeof(nvrm_str) :
				    nvrm_fields[j].kind == NVRM_K_LIST ?
				    sizeof(nvrm_list) : sizeof(nvrm_version_field);
			}
			CHECK_EQ(found, 1);
			rows += found;
			pos += sz;
		}
		CHECK_EQ(pos, offsetof(nvrm_device_info, caps));
		/* The rows of the members appended after the 1.0 layout, from
		 * rm_sm_version on, are checked separately below. */
		for (j = 0; j < nvrm_nfields; j++)
			if (NVRM_ADDED_AFTER_1_0(nvrm_fields[j].offset))
				appended++;
		CHECK_EQ(rows + appended, nvrm_nfields);
		/* NVRM_NFIELDS_1_0 is the table position where the appended
		 * rows start: the rows before it are 1.0 rows, every row from
		 * it on was added later (a row inserted mid-table fails here),
		 * and a duplicated row is caught by the count and by the
		 * pairwise distinct offsets. */
		CHECK_EQ(nvrm_nfields - appended, NVRM_NFIELDS_1_0);
		CHECK_EQ(appended, 5 + 21);
		for (j = 0; j < nvrm_nfields; j++) {
			unsigned k;

			CHECK(NVRM_ADDED_AFTER_1_0(nvrm_fields[j].offset) ==
			    (j >= NVRM_NFIELDS_1_0));
			for (k = j + 1; k < nvrm_nfields; k++)
				CHECK(nvrm_fields[j].offset !=
				    nvrm_fields[k].offset);
		}
	}
	/* ... and the whole struct is tied, not only the part before the
	 * capabilities: the capability array, the decorator count and the
	 * decorator names follow each other with nothing in between, and
	 * nothing follows the names.  A member added anywhere fails here until
	 * it has a row (or is one of these). */
	{
		nvrm_device_info *np = NULL;
		const size_t al = _Alignof(const char *);
		size_t caps_end = offsetof(nvrm_device_info, caps) +
		    sizeof(np->caps);
		size_t cnt_end = offsetof(nvrm_device_info, ndecorators) +
		    sizeof(np->ndecorators);

		CHECK_EQ(offsetof(nvrm_device_info, ndecorators), caps_end);
		CHECK_EQ(offsetof(nvrm_device_info, decorators),
		    (cnt_end + al - 1) / al * al);
		CHECK_EQ(offsetof(nvrm_device_info, rm_sm_version),
		    offsetof(nvrm_device_info, decorators) +
		    sizeof(np->decorators));
		CHECK_EQ(offsetof(nvrm_device_info, lib_caps),
		    offsetof(nvrm_device_info, vram_free) +
		    sizeof(np->vram_free));
		/* NVRM_2.6 appended the two members that say where the
		 * compute capability is from */
		CHECK_EQ(offsetof(nvrm_device_info, compute_capability_row),
		    offsetof(nvrm_device_info, lib_caps) + sizeof(np->lib_caps));
		CHECK_EQ(sizeof(nvrm_device_info),
		    offsetof(nvrm_device_info, sm_version_agrees) +
		    sizeof(np->sm_version_agrees));
		CHECK_EQ(sizeof(np->lib_caps) / sizeof(np->lib_caps[0]),
		    NVRM_NLIBCAPS);
		CHECK_EQ(sizeof(np->caps) / sizeof(np->caps[0]), NVRM_NCAPS);
		CHECK_EQ(sizeof(np->decorators) / sizeof(np->decorators[0]),
		    NVRM_MAX_DECORATORS);
	}
	/* a fresh info says "not queried" everywhere */
	{
		nvrm_device_info info;

		nvrm_info_init(&info);
		CHECK_EQ(info.uuid.reason, NVRM_R_NOT_QUERIED);
		CHECK_EQ(info.classes.reason, NVRM_R_NOT_QUERIED);
		CHECK_EQ(info.sm_count.reason, NVRM_R_NOT_QUERIED);
		CHECK_EQ(info.caps[NVRM_NCAPS - 1].reason, NVRM_R_NOT_QUERIED);
		CHECK(!info.vbios.version.available);
		CHECK_STR(info.vbios.version.reason, "not_queried");
	}
}

static void
test_accessors_refresh_json_table(void)
{
	nvrm_ctx *ctx;
	nvrm_field tab[64];
	unsigned i, n;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;

	reset_env();
	CHECK_EQ(nvrm_info_nfields(), nvrm_nfields);
	CHECK(nvrm_info_field(0) == &nvrm_fields[0]);
	CHECK(nvrm_info_field(nvrm_nfields) == NULL);

	/* refresh fails when the system call to the driver fails */
	ctx = must_enum("discrete");
	close(nvrm_fake_fd());
	CHECK_EQ(nvrm_device_refresh(nvrm_device_get(ctx, 0)), NVRM_E_IO);
	CHECK_EQ(info_of(ctx, 0)->gpc_count.reason, NVRM_R_OS_CALL_FAILED);
	nvrm_close(ctx);
	/* a version's own failed system call also makes refresh fail */
	reset_env();
	ctx = must_enum("discrete");
	nvrm_fake_inject_str_fail(NVRM_SP_VBIOS, NVRM_R_OS_CALL_FAILED);
	CHECK_EQ(nvrm_device_refresh(nvrm_device_get(ctx, 0)), NVRM_E_IO);
	t_check_unavailable_version_field(info_of(ctx, 0), "vbios", "",
	    "os_call_failed");
	nvrm_close(ctx);
	reset_env();
	/* a failed system call during enumeration fails it, in a string, a
	 * list or a capability alone; the message names the GPU */
	{
		char err[200];
		int rc;

		nvrm_fake_inject_uuid_fail(NVRM_R_OS_CALL_FAILED);
		ctx = enum_profile("discrete", &rc, err, sizeof(err));
		CHECK_EQ(rc, NVRM_E_IO);
		CHECK(ctx == NULL && strstr(err, "reading GPU 0") != NULL);
		reset_env();
		nvrm_fake_inject_classes_fail(NVRM_R_OS_CALL_FAILED);
		ctx = enum_profile("discrete", &rc, err, sizeof(err));
		CHECK_EQ(rc, NVRM_E_IO);
		reset_env();
		nvrm_fake_inject(NVRM_P_CAP_ATS, NVRM_R_OS_CALL_FAILED);
		ctx = enum_profile("discrete", &rc, err, sizeof(err));
		CHECK_EQ(rc, NVRM_E_IO);
		reset_env();
		/* the second GPU fails: the first is released, nothing leaks */
		nvrm_fake_inject(NVRM_P_CAP_ATS, NVRM_R_OS_CALL_FAILED);
		ctx = enum_profile("discrete,unified", &rc, err, sizeof(err));
		CHECK_EQ(rc, NVRM_E_IO);
		reset_env();
	}

	/* the emitter does not depend on the order of the field table: a
	 * group whose rows are not adjacent still gives valid JSON */
	ctx = must_enum("discrete");
	n = nvrm_nfields;
	for (i = 1; i < n; i++)
		tab[i - 1] = nvrm_fields[i];
	tab[n - 1] = nvrm_fields[0];	/* the first identity row moves last */
	fp = open_memstream(&buf, &len);
	CHECK_EQ(nvrm_json_device_fields(nvrm_device_get(ctx, 0), fp, tab, n), 0);
	fflush(fp);
	CHECK(strstr(buf, "}\"") == NULL);	/* a missing comma */
	CHECK(strstr(buf, "{,") == NULL && strstr(buf, ",,") == NULL &&
	    strstr(buf, ",}") == NULL);		/* a stray comma */
	CHECK(strstr(buf, "\"pci_domain\"") != NULL);
	fclose(fp);
	free(buf);
	nvrm_close(ctx);
}

static void
abort_handler(int sig)
{
	(void)sig;
	exit(77);		/* flush the coverage data, then report */
}

static void
test_field_reason_and_masks(void)
{
	nvrm_device_info info;
	nvrm_field bad = { "gpu", "x", 99, 0, 0, "x" };
	nvrm_enum_opts o = { "fake" };
	nvrm_ctx *ctx;
	char err[100];
	pid_t pid;
	int st;

	reset_env();
	nvrm_info_init(&info);
	CHECK(nvrm_field_reason(&info, &nvrm_fields[0]) == &info.pci_domain.reason);
	/* an unknown field kind aborts instead of guessing an offset */
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		signal(SIGABRT, abort_handler);
		(void)nvrm_field_reason(&info, &bad);
		_exit(1);
	}
	waitpid(pid, &st, 0);
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 77);

	/* a GPC mask wider than the TPC walk covers is not reported as a count */
	nvrm_fake_inject_value(NVRM_P_GPC_MASK, (1ULL << 40) | 1);
	ctx = must_enum("discrete");
	CHECK(!NVRM_HAVE(info_of(ctx, 0)->gpc_count));
	CHECK_EQ(info_of(ctx, 0)->gpc_count.reason, NVRM_R_VALUE_UNUSABLE);
	CHECK(!NVRM_HAVE(info_of(ctx, 0)->tpc_count));
	CHECK(!NVRM_HAVE(info_of(ctx, 0)->sm_count));
	nvrm_close(ctx);
	reset_env();

	/* the default (least privilege) descriptors still enumerate and refresh */
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_device_refresh(nvrm_device_get(ctx, 0)), NVRM_OK);
	nvrm_close(ctx);
	/* the explicit opt-in for allocation (the device descriptor cannot map memory) */
	o.flags = NVRM_ENUM_ALLOW_ALLOC;
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	nvrm_close(ctx);
	/* a bit the library does not know, including the retired bit 0 of the
	 * old positional member, is refused rather than read as a privilege */
	o.flags = 1;
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_E_INVAL);
	CHECK(ctx == NULL && strstr(err, "unknown enumeration flags") != NULL);
	o.flags = NVRM_ENUM_ALLOW_ALLOC | 0x100;
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_E_INVAL);
	/* each reserved word must be zero */
	{
		unsigned i;

		o.flags = 0;
		for (i = 0; i < 4; i++) {
			memset(o.reserved, 0, sizeof(o.reserved));
			o.reserved[i] = 1u << i;
			ctx = (nvrm_ctx *)1;
			CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_E_INVAL);
			CHECK(ctx == NULL && strstr(err, "reserved must be zero") != NULL);
		}
		memset(o.reserved, 0, sizeof(o.reserved));
		CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
		nvrm_close(ctx);
	}
}

/* ---- Capsicum helper ----------------------------------------------------- */

/* The capabilities the library derives from the backend: semaphores need a
 * channel, events need an OS event.  The fake has both; a backend with one
 * of them missing says so, with the source derived. */
static void
check_libcaps(const char *name, const nvrm_backend_ops *be, int sems,
    int events)
{
	nvrm_enum_opts o = { name };
	nvrm_ctx *ctx = NULL;
	const nvrm_device_info *i;
	char err[200];

	nvrm_registry_reset();
	CHECK_EQ(nvrm_backend_register(be), NVRM_OK);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	i = info_of(ctx, 0);
	CHECK(NVRM_HAVE(i->lib_caps[NVRM_LIBCAP_SEMAPHORES]));
	CHECK_EQ(i->lib_caps[NVRM_LIBCAP_SEMAPHORES].value, sems);
	CHECK_EQ(i->lib_caps[NVRM_LIBCAP_SEMAPHORES].source, NVRM_S_DERIVED);
	CHECK(NVRM_HAVE(i->lib_caps[NVRM_LIBCAP_EVENTS]));
	CHECK_EQ(i->lib_caps[NVRM_LIBCAP_EVENTS].value, events);
	CHECK_EQ(i->lib_caps[NVRM_LIBCAP_EVENTS].source, NVRM_S_DERIVED);
	/* the index of the library capabilities follows the others */
	CHECK_STR(nvrm_cap_name(NVRM_NCAPS + NVRM_LIBCAP_SEMAPHORES),
	    "semaphores");
	CHECK_STR(nvrm_cap_name(NVRM_NCAPS + NVRM_LIBCAP_EVENTS), "events");
	nvrm_close(ctx);
}

static void
test_library_capabilities(void)
{
	nvrm_backend_ops be = nvrm_backend_fake_ops;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;
	nvrm_ctx *ctx;

	be.name = "fake-libcaps";
	check_libcaps("fake-libcaps", &be, 1, 1);
	be.event = NULL;
	check_libcaps("fake-libcaps", &be, 1, 0);
	be.chan = NULL;
	check_libcaps("fake-libcaps", &be, 0, 0);
	nvrm_registry_reset();
	nvrm_registry_builtin();
	/* the JSON lists them in the capabilities array, after the others */
	ctx = must_enum("discrete");
	fp = open_memstream(&buf, &len);
	nvrm_json_device(nvrm_device_get(ctx, 0), fp);
	fflush(fp);
	CHECK(strstr(buf, "{\"index\":7,\"name\":\"semaphores\","
	    "\"available\":true,\"value\":true,\"source\":\"derived\"}") !=
	    NULL);
	CHECK(strstr(buf, "{\"index\":8,\"name\":\"events\","
	    "\"available\":true,\"value\":true,\"source\":\"derived\"}") !=
	    NULL);
	fclose(fp);
	free(buf);
	nvrm_close(ctx);
}

static void
test_cap_helper(void)
{
	static const unsigned long a[] = { 1 }, b[] = { 2 };
	int p[2];

	CHECK_EQ(nvrm_cap_limit_fd(-1, a, 1), NVRM_E_CAPSICUM);
	CHECK_EQ(pipe(p), 0);
	CHECK_EQ(nvrm_cap_limit_fd(p[0], a, 1), NVRM_OK);
	/* a limit can only be narrowed: a disjoint set is refused */
	CHECK_EQ(nvrm_cap_limit_fd(p[0], b, 1), NVRM_E_CAPSICUM);
	close(p[0]);
	close(p[1]);
}
