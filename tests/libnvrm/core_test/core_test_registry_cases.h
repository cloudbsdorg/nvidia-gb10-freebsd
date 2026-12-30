/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test_registry_cases.h - 5 test cases: registry, two_gpus, enumerate_selection, ... of core_test.  Included by core_test.c, in order; not a file of its own.
 */

/* The two host platforms the attribute rule is checked on (platform/<arch>/). */
#define HOST_ARM64	nvrm_platform_by_name("arm64")
#define HOST_AMD64	nvrm_platform_by_name("amd64")

/* The family rows of every chip (nvrm_chip.h), newest chip first. */
static const nvrm_family *
fam_table(void)
{
	unsigned n;

	return (nvrm_family_rows(&n));
}

static unsigned
fam_count(void)
{
	unsigned n;

	(void)nvrm_family_rows(&n);
	return (n);
}

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

/* ---- helpers ----------------------------------------------------------- */

static int rm_access_result = -1;

static int
stub_access(const char *p)
{
	(void)p;
	return (rm_access_result);
}

static const nvrm_rm_sys stub_sys = { NULL, NULL, NULL, NULL, stub_access };

static void
reset_env(void)
{
	unsetenv("NVRM_BACKEND");
	unsetenv("NVRM_FAKE_PROFILE");
	unsetenv("NVRM_FAKE_FAIL");
	nvrm_fake_inject_clear();
	fail_calloc_at(0);
	nvrm_issetugid_hook = NULL;
}

static nvrm_ctx *
enum_profile(const char *profile, int *rc, char *err, size_t errlen)
{
	nvrm_enum_opts o = { "fake" };
	nvrm_ctx *ctx;

	setenv("NVRM_FAKE_PROFILE", profile, 1);
	*rc = nvrm_enumerate(&ctx, &o, err, errlen);
	return (ctx);
}

static const nvrm_device_info *
info_of(nvrm_ctx *ctx, unsigned i)
{
	return (nvrm_device_info_get(nvrm_device_get(ctx, i)));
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

/*
 * A value the device cannot report: it is absent, and it says why.  The
 * reason of a value is read through its address, so one helper serves every
 * kind of value the device model has.  An expected reason of -1 says that
 * the value must be absent but that which reason it carries does not
 * matter.
 */
struct absent_value {
	const int	*reason;	/* the reason field of the value */
	int		expected;	/* the reason it must carry, or -1 */
};

static void
expect_absent(const struct absent_value *values, unsigned n)
{
	unsigned i;

	for (i = 0; i < n; i++) {
		CHECK(*values[i].reason != NVRM_R_NONE);
		if (values[i].expected >= 0)
			CHECK_EQ(*values[i].reason, values[i].expected);
	}
}

/* ---- registry ---------------------------------------------------------- */

static int probe_yes(void) { return (1); }
static int probe_no(void) { return (0); }

static void
test_registry(void)
{
	nvrm_backend_ops a = nvrm_backend_fake_ops, b = nvrm_backend_fake_ops;
	nvrm_backend_ops c = nvrm_backend_fake_ops;
	unsigned i;

	nvrm_registry_reset();
	CHECK(nvrm_backend_select(NULL) == NULL);	/* empty: nothing */
	CHECK(nvrm_backend_select("fake") == NULL);

	a.name = "a"; a.probe = probe_yes; a.score = 5;
	b.name = "b"; b.probe = probe_yes; b.score = 9;
	c.name = "c"; c.probe = probe_no; c.score = 99;
	CHECK_EQ(nvrm_backend_register(&a), NVRM_OK);
	CHECK_EQ(nvrm_backend_register(&b), NVRM_OK);
	CHECK_EQ(nvrm_backend_register(&c), NVRM_OK);
	/* the best usable one wins; an unusable one never does */
	CHECK(nvrm_backend_select(NULL) == &b);
	CHECK(nvrm_backend_select("a") == &a);
	CHECK(nvrm_backend_select("c") == &c);	/* by name, no probe */
	CHECK(nvrm_backend_select("nope") == NULL);

	/* a later one with a lower score does not displace the best */
	nvrm_registry_reset();
	nvrm_backend_register(&b);
	nvrm_backend_register(&a);
	CHECK(nvrm_backend_select(NULL) == &b);

	/* the registry is bounded */
	nvrm_registry_reset();
	for (i = 0; i < 8; i++)
		CHECK_EQ(nvrm_backend_register(&a), NVRM_OK);
	CHECK_EQ(nvrm_backend_register(&a), NVRM_E_INVAL);

	/* builtins: rm and fake register themselves; rm is the default when
	 * its control device exists, never when it does not. */
	nvrm_registry_reset();
	nvrm_registry_builtin();
	CHECK(nvrm_backend_select("rm") == &nvrm_backend_rm_ops);
	CHECK(nvrm_backend_select("fake") == &nvrm_backend_fake_ops);
	nvrm_rm_set_sys(&stub_sys);
	rm_access_result = -1;
	CHECK(nvrm_backend_select(NULL) == NULL);	/* the fake is never auto */
	rm_access_result = 0;
	CHECK(nvrm_backend_select(NULL) == &nvrm_backend_rm_ops);
	nvrm_rm_set_sys(NULL);
	CHECK(nvrm_backend_fake_ops.probe() == 0);
	nvrm_registry_reset();
	nvrm_registry_builtin();
}

/* ---- enumeration and its failure paths --------------------------------- */

static void
test_two_gpus(void)
{
	nvrm_ctx *ctx;

	reset_env();
	/* two GPUs: ids, order, bounds */
	ctx = must_enum("discrete,unified");
	CHECK_EQ(nvrm_device_count(ctx), 2);
	CHECK(nvrm_device_get(ctx, 2) == NULL);
	CHECK(nvrm_device_get(ctx, 0) != nvrm_device_get(ctx, 1));
	CHECK(info_of(ctx, 0)->rm_gpu_id.value !=
	    info_of(ctx, 1)->rm_gpu_id.value);
	nvrm_close(ctx);
}

/* the backend the environment names, and the set-id rule. */
static void
test_enumerate_selection(nvrm_enum_opts *o, char *err, size_t errlen)
{
	nvrm_ctx *ctx;
	int rc;

	/* no backend: no rm device, no selection */
	ctx = (nvrm_ctx *)1;
	rc = nvrm_enumerate(&ctx, NULL, err, errlen);
	CHECK_EQ(rc, NVRM_E_NOBACKEND);
	CHECK(ctx == NULL);
	CHECK(strstr(err, "kernel module is not loaded") != NULL);
	CHECK(strstr(err, "NVRM_BACKEND=fake") != NULL && strstr(err, "set-user-ID") != NULL);
	/* an unknown name is a different message */
	o->backend = "nope";
	rc = nvrm_enumerate(&ctx, o, err, errlen);
	CHECK_EQ(rc, NVRM_E_NOBACKEND);
	CHECK(strstr(err, "no such backend") != NULL);
	o->backend = NULL;
	/* a NULL error buffer, and a zero length, are allowed */
	CHECK_EQ(nvrm_enumerate(&ctx, o, NULL, 0), NVRM_E_NOBACKEND);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, 0), NVRM_E_NOBACKEND);

	/* the environment selects the backend; an empty value means none */
	setenv("NVRM_BACKEND", "fake", 1);
	rc = nvrm_enumerate(&ctx, NULL, err, errlen);
	CHECK_EQ(rc, NVRM_OK);
	CHECK_STR(nvrm_backend_name(ctx), "fake");
	CHECK_EQ(nvrm_device_count(ctx), 1);
	nvrm_close(ctx);
	setenv("NVRM_BACKEND", "", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, NULL, err, errlen),
	    NVRM_E_NOBACKEND);
	/* a set-id program ignores the environment (control: not set-id) */
	setenv("NVRM_BACKEND", "fake", 1);
	nvrm_issetugid_hook = probe_yes;
	CHECK_EQ(nvrm_enumerate(&ctx, NULL, err, errlen),
	    NVRM_E_NOBACKEND);
	nvrm_issetugid_hook = probe_no;
	CHECK_EQ(nvrm_enumerate(&ctx, NULL, err, errlen), NVRM_OK);
	nvrm_close(ctx);
	/* an explicit option still works for a set-id program */
	nvrm_issetugid_hook = probe_yes;
	o->backend = "fake";
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_OK);
	nvrm_close(ctx);
	nvrm_close(NULL);
	reset_env();
}

/* an injected failure at every step, and out of memory at every
 * allocation: each leaves no context behind. */
static void
test_enumerate_failures(nvrm_enum_opts *o, char *err, size_t errlen)
{
	nvrm_ctx *ctx = NULL;

	/* injected failures at every step, each leaves no context behind */
	o->backend = "fake";
	setenv("NVRM_FAKE_FAIL", "open", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_OPEN);
	CHECK(ctx == NULL);
	setenv("NVRM_FAKE_FAIL", "version", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_VERSION);
	CHECK(strstr(err, NVRM_RM_VERSION) != NULL);
	setenv("NVRM_FAKE_FAIL", "list", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_IO);
	/* zero GPUs is a result, not an error: OK, an empty context */
	setenv("NVRM_FAKE_FAIL", "nogpu", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_OK);
	CHECK(ctx != NULL);
	CHECK_EQ(nvrm_device_count(ctx), 0);
	CHECK(nvrm_device_get(ctx, 0) == NULL);
	CHECK_STR(nvrm_backend_name(ctx), "fake");
	nvrm_close(ctx);
	ctx = NULL;
	setenv("NVRM_FAKE_FAIL", "gpu_open", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_IO);
	setenv("NVRM_FAKE_FAIL", "limit", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_CAPSICUM);
	CHECK(strstr(err, "capability mode") != NULL);
	unsetenv("NVRM_FAKE_FAIL");

	/* out of memory at each allocation: context, backend, GPU 0, GPU 1
	 * (the second GPU's failure frees the first) */
	setenv("NVRM_FAKE_PROFILE", "discrete,unified", 1);
	fail_calloc_at(1);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_NOMEM);
	fail_calloc_at(2);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_NOMEM);
	fail_calloc_at(3);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_NOMEM);
	fail_calloc_at(4);
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_E_NOMEM);
	CHECK(ctx == NULL);
	fail_calloc_at(5);			/* control: one past the last */
	CHECK_EQ(nvrm_enumerate(&ctx, o, err, errlen), NVRM_OK);
	nvrm_close(ctx);
}

static void
test_enumerate(void)
{
	nvrm_enum_opts o = { NULL };
	char err[256];

	reset_env();
	nvrm_registry_reset();
	nvrm_registry_builtin();
	nvrm_rm_set_sys(&stub_sys);
	rm_access_result = -1;

	test_enumerate_selection(&o, err, sizeof(err));
	test_enumerate_failures(&o, err, sizeof(err));

	test_two_gpus();
	nvrm_rm_set_sys(NULL);
}

/* ---- the device model -------------------------------------------------- */

/* Every source label is pinned: which layer supplied each value.  A new field
 * needs a name in one group, so its label is a decision, not a default. */
typedef struct source_group {
	int source;
	const char *const *names;
	size_t count;
} source_group;

#define SOURCE_COUNT(a)	(sizeof(a) / sizeof((a)[0]))
#define SOURCE_GROUP(s, n)	{ (s), (n), SOURCE_COUNT(n) }

static const char *const field_os[] = {
	"pci_domain", "pci_bus", "pci_slot", "pci_function",
	"pci_vendor", "pci_device",
};
static const char *const field_rm[] = {
	"pci_subsystem_vendor", "pci_subsystem_device", "pci_revision",
	"rm_gpu_id", "uuid", "device_name", "architecture", "implementation",
	"sm_version_major", "sm_version_minor", "rm_sm_version",
	"gpc_count", "tpc_count", "classes", "vram_size", "bar1_size",
	"max_page_size", "numa_node", "vbios", "gsp_firmware",
	"mp_per_tpc", "max_warps_per_mp",
	"zcull_width_align_pixels", "zcull_height_align_pixels",
	"zcull_aliquot_total", "zcull_region_multiplier",
	"zcull_region_header_bytes", "zcull_subregion_header_bytes",
	"vram_free",
};
static const char *const field_derived[] = {
	"chip_id", "compute_capability_major", "compute_capability_minor",
	"sm_count", "chipset_name", "vram_used", "compute_capability_row",
	"sm_version_agrees",
};
static const char *const field_family[] = {
	"cls_gpfifo", "cls_compute", "cls_eng3d", "cls_copy", "family",
	"page_sizes", "cls_eng2d", "cls_m2mf", "cls_vdec",
	"max_blocks_per_mp", "max_smem_per_wg", "sm_smem_sizes",
};
static const char *const field_os_new[] = {
	"nc_flush_granularity",
};
static const source_group field_sources[] = {
	SOURCE_GROUP(NVRM_S_OS, field_os),
	SOURCE_GROUP(NVRM_S_OS, field_os_new),
	SOURCE_GROUP(NVRM_S_RM, field_rm),
	SOURCE_GROUP(NVRM_S_DERIVED, field_derived),
	SOURCE_GROUP(NVRM_S_FAMILY, field_family),
};
static const char *const cap_rm[] = {
	"dmabuf_export", "ats", "self_hosted", "display_enabled", "soc",
	"coherent_gpu_memory",
};
static const char *const cap_os[] = { "os_device_wc_active" };
static const source_group cap_sources[] = {
	SOURCE_GROUP(NVRM_S_RM, cap_rm),
	SOURCE_GROUP(NVRM_S_OS, cap_os),
};
