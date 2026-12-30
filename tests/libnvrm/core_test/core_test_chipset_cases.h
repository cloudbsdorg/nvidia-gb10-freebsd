/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test_chipset_cases.h - 5 test cases: chipset_and_capability, family_match, decorators, ... of core_test.  Included by core_test.c, in order; not a file of its own.
 */

/*
 * The chipset table names the chips; the compute capability table gives the
 * capability of the chips whose capability is known.  The two must not
 * drift: a chip that has a capability has a name, and a chip that has a
 * name has a capability unless the table of the gaps below says so.  A chip
 * added to one table and not the other is caught here.
 */
static void
test_chipset_and_capability(void)
{
	static const struct {
		uint64_t	architecture, implementation;
	} no_capability[] = {
		{ 0x1a0, 0x03 },	/* GB110: the capability is not known */
		{ 0x1a0, 0x04 },	/* GB112: the capability is not known */
		{ 0x1b0, 0x00 },	/* GB200: the capability is not known */
		{ 0x1b0, 0x0c },	/* GB20C: the capability is not known */
	};
	uint64_t pairs[128];
	uint32_t major, minor;
	unsigned n, i, j;

	/* the direction of the lookup, one case each way: a chip with a
	 * capability returns 1 and is in no gap, a chip in the table of the
	 * gaps returns 0 */
	CHECK_EQ(nvrm_compute_capability_for(0x1a0, 0x00, &major, &minor), 1);
	for (j = 0; j < sizeof(no_capability) / sizeof(no_capability[0]); j++) {
		CHECK(no_capability[j].architecture != 0x1a0 ||
		    no_capability[j].implementation != 0x00);
		CHECK_EQ(nvrm_compute_capability_for(
		    no_capability[j].architecture,
		    no_capability[j].implementation, &major, &minor), 0);
	}
	n = nvrm_chipset_pairs(pairs, sizeof(pairs) / sizeof(pairs[0]));
	CHECK(n > 0);
	for (i = 0; i < n; i += 2) {
		int gap = 0;

		CHECK(nvrm_chipset_name_for(pairs[i], pairs[i + 1]) != NULL);
		for (j = 0;
		    j < sizeof(no_capability) / sizeof(no_capability[0]); j++)
			if (no_capability[j].architecture == pairs[i] &&
			    no_capability[j].implementation == pairs[i + 1])
				gap = 1;
		if (nvrm_compute_capability_for(pairs[i], pairs[i + 1], &major,
		    &minor) == 0)
			CHECK(gap);
		else
			CHECK(!gap);
	}
	/* every chip of the compute capability table has a name */
	n = nvrm_compute_pairs(pairs, sizeof(pairs) / sizeof(pairs[0]));
	CHECK(n > 0);
	for (i = 0; i < n; i += 2) {
		if (pairs[i + 1] == UINT64_MAX)
			continue;	/* the whole architecture */
		CHECK(nvrm_chipset_name_for(pairs[i], pairs[i + 1]) != NULL);
	}
}

/*
 * The compute capability of a chip with no row of its own comes from the row of
 * its architecture that answers the same SM version the RM reports: the number
 * is the key to a row, never a value.  Rows that share an SM version have one
 * capability; a version no row of the architecture answers leaves the
 * capability unavailable and says so.
 */
static const nvrm_device_info *
enum_identity(nvrm_ctx **ctx, uint64_t arch, uint64_t impl, uint64_t sm)
{
	reset_env();
	nvrm_fake_inject_value(NVRM_P_ARCHITECTURE, arch);
	nvrm_fake_inject_value(NVRM_P_IMPLEMENTATION, impl);
	nvrm_fake_inject_value(NVRM_P_SM_VERSION, sm);
	*ctx = must_enum("discrete");
	return (info_of(*ctx, 0));
}

static void
test_capability_by_sm_version(void)
{
	enum { AMPERE = NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GA100,
	    BLACKWELL = NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GB200,
	    UNLISTED = 0x7e, SM_8_06 = 0x806, SM_8_02 = 0x802,
	    SM_12_00 = 0xc00, SM_UNKNOWN = 0x999 };
	const nvrm_device_info *i;
	nvrm_ctx *ctx;

	/* an unlisted implementation of Ampere that answers 8.6 is 8.6 */
	i = enum_identity(&ctx, AMPERE, UNLISTED, SM_8_06);
	CHECK(NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.value, 8);
	CHECK_EQ(i->compute_capability_minor.value, 6);
	CHECK_EQ(i->compute_capability_major.source, NVRM_S_SM_VERSION);
	CHECK_EQ(i->compute_capability_row.value,
	    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA102);
	CHECK_EQ(i->sm_version_agrees.value, 1);
	CHECK_EQ(i->sm_version_agrees.source, NVRM_S_SM_VERSION);
	nvrm_close(ctx);
	/* the whole code is the key: a code with a bit above 32 that ends as
	 * 8.6 is not the code of any row */
	i = enum_identity(&ctx, AMPERE, UNLISTED,
	    SM_8_06 | (UINT64_C(1) << 32));
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.reason, NVRM_R_SM_VERSION_UNKNOWN);
	nvrm_close(ctx);
	/* one that answers 8.2 is 8.0, as GA100 is: the number itself is not
	 * the capability (8.2 would be) */
	i = enum_identity(&ctx, AMPERE, UNLISTED, SM_8_02);
	CHECK_EQ(i->compute_capability_major.value, 8);
	CHECK_EQ(i->compute_capability_minor.value, 0);
	CHECK_EQ(i->compute_capability_row.value,
	    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA100);
	nvrm_close(ctx);
	/* a version no row of the architecture answers: refused by name */
	i = enum_identity(&ctx, AMPERE, UNLISTED, SM_UNKNOWN);
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.reason, NVRM_R_SM_VERSION_UNKNOWN);
	CHECK_EQ(i->compute_capability_minor.reason, NVRM_R_SM_VERSION_UNKNOWN);
	CHECK_EQ(i->rm_sm_version.value, SM_UNKNOWN);
	nvrm_close(ctx);
	/* a version that is a row of another architecture only */
	i = enum_identity(&ctx, AMPERE, UNLISTED, SM_12_00);
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.reason, NVRM_R_SM_VERSION_UNKNOWN);
	nvrm_close(ctx);
	/* the same version in its own architecture is found */
	i = enum_identity(&ctx, BLACKWELL, UNLISTED, SM_12_00);
	CHECK_EQ(i->compute_capability_major.value, 12);
	CHECK_EQ(i->compute_capability_minor.value, 0);
	nvrm_close(ctx);
	/* an unknown architecture has no row to look in */
	i = enum_identity(&ctx, 0x123, UNLISTED, SM_8_06);
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	nvrm_close(ctx);
	/* no implementation: the chip may have a row of its own, the code
	 * alone does not say */
	reset_env();
	nvrm_fake_inject_value(NVRM_P_ARCHITECTURE, AMPERE);
	nvrm_fake_inject_value(NVRM_P_SM_VERSION, SM_8_06);
	nvrm_fake_inject(NVRM_P_IMPLEMENTATION, NVRM_R_NO_CONTROL);
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.reason, NVRM_R_INPUT_MISSING);
	CHECK_EQ(i->compute_capability_row.reason, NVRM_R_INPUT_MISSING);
	nvrm_close(ctx);
	/* no SM version: the pair is no row */
	i = enum_identity(&ctx, AMPERE, UNLISTED, 0);
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	nvrm_close(ctx);
}

/* A chip with a row keeps it whatever the card answers, and says when the
 * answer is another version than the row's.  0xa04 is what an RTX 5060 Ti
 * (GB206) answered in the test boot 20261122T095018Z, recorded in
 * tests/data/nvrm-info-boot-20261122T095018Z/nvrm-info.json (raw 2564): read
 * from a card; 0x806 is the answer of another architecture. */
static void
test_row_kept_when_sm_differs(void)
{
	enum { GB206 = NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GB206,
	    BLACKWELL = NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GB200 };
	const nvrm_device_info *i;
	nvrm_ctx *ctx;

	i = enum_identity(&ctx, BLACKWELL, GB206, 0xa04);
	CHECK_EQ(i->compute_capability_major.value, 12);
	CHECK_EQ(i->compute_capability_major.source, NVRM_S_DERIVED);
	CHECK_EQ(i->compute_capability_row.value, GB206);
	CHECK_EQ(i->sm_version_agrees.value, 1);
	nvrm_close(ctx);
	i = enum_identity(&ctx, BLACKWELL, GB206, 0x806);
	CHECK_EQ(i->compute_capability_major.value, 12);
	CHECK_EQ(i->compute_capability_minor.value, 0);
	CHECK_EQ(i->compute_capability_major.source, NVRM_S_DERIVED);
	CHECK_EQ(i->sm_version_agrees.value, 0);
	nvrm_close(ctx);
}

/* Every row has the SM version its chip answers, and the rows that share one
 * have the same capability: a row found by the version cannot disagree with
 * another that answers it. */
static void
test_sm_version_rows_agree(void)
{
	const nvrm_chip *const *list;
	unsigned c, i, d, e, n;

	list = nvrm_chip_list(&n);
	for (c = 0; c < n; c++)
		for (i = 0; i < list[c]->ncompute; i++) {
			const nvrm_compute_row *a = &list[c]->compute[i];

			CHECK(a->rm_sm != 0);
			for (d = 0; d < n; d++)
				for (e = 0; e < list[d]->ncompute; e++) {
					const nvrm_compute_row *b =
					    &list[d]->compute[e];

					if (a->architecture != b->architecture ||
					    a->rm_sm != b->rm_sm)
						continue;
					CHECK_EQ(a->major, b->major);
					CHECK_EQ(a->minor, b->minor);
				}
		}
}

/* Each row's SM version says where it is from: a real card's answer (with the
 * test boot that recorded it) or the RM header's value, which no card has
 * confirmed.  Two rows are measured today, GA106 and GB206; the header is
 * not proof of what a card answers (GB206 answered 10_04, the header lists
 * 12_00 for the GB20x chips). */
static void
test_sm_version_provenance(void)
{
	const nvrm_chip *const *list;
	unsigned c, i, n, measured = 0;

	list = nvrm_chip_list(&n);
	for (c = 0; c < n; c++)
		for (i = 0; i < list[c]->ncompute; i++) {
			const nvrm_compute_row *r = &list[c]->compute[i];

			if (r->sm_run == NULL)
				continue;
			measured++;
			CHECK(strstr(r->sm_run, "test boot") != NULL);
			/* each run says which card answered, and the code */
			if (r->architecture ==
			    NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GA100) {
				CHECK_EQ(r->implementation,
				    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GA106);
				CHECK(strstr(r->sm_run, "GA106M") != NULL);
				CHECK_EQ(r->rm_sm, 0x806);
			} else {
				CHECK_EQ(r->implementation,
				    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GB206);
				CHECK(strstr(r->sm_run, "RTX 5060 Ti") != NULL);
				CHECK_EQ(r->rm_sm, 0xa04);
			}
		}
	CHECK_EQ(measured, 2);
}

static void
test_family_match(void)
{
	static const uint64_t named[] = { 5, UINT64_MAX };
	static const nvrm_family tab[] = {
		{ .name = "named", .architecture = 7, .impls = named },
		{ .name = "default", .architecture = 7 },
		{ .name = "other", .architecture = 8 },
		{ .name = "second-default", .architecture = 7 },
	};

	/* the row that names the implementation, else the default row of the
	 * architecture (the first, when there are two); nothing else decides */
	CHECK(nvrm_family_match(tab, 4, 7, 5) == &tab[0]);
	CHECK(nvrm_family_match(tab, 4, 7, 6) == &tab[1]);
	CHECK(nvrm_family_match(tab, 4, 8, 0) == &tab[2]);
	CHECK(nvrm_family_match(tab, 4, 9, 0) == NULL);
	CHECK(nvrm_family_match(tab, 4, 0, 0) == NULL);	/* no architecture */
	CHECK(nvrm_family_match(tab, 0, 7, 5) == NULL);
	/* a row with every page-size slot used: the scan ends on the count */
	{
		static const nvrm_family wide[] = {
			{ .name = "wide", .architecture = 1,
			    .cls_gpfifo = 1, .cls_compute = 2,
			    .sm_smem_sizes = { 1, 2, 3, 4, 5, 6, 7, 8 },
			    .page_sizes = { 1, 2, 3, 4, 5, 6, 7, 8 } },
		};
		nvrm_device_info info;

		nvrm_info_init(&info);
		info.classes.reason = NVRM_R_NONE;
		info.classes.count = 2;
		info.classes.value[0] = 1;
		info.classes.value[1] = 2;
		info.architecture.reason = NVRM_R_NONE;
		info.architecture.value = 1;
		info.implementation.reason = NVRM_R_NONE;
		info.implementation.value = 0;
		info.max_page_size.reason = NVRM_R_NONE;
		info.max_page_size.value = 6;
		nvrm_apply_family(&info, wide, 1);
		CHECK_EQ(info.page_sizes.count, 6);
		/* every shared memory slot is used: the scan ends on the count */
		CHECK_EQ(info.sm_smem_sizes.count, 8);
		info.max_page_size.value = 100;
		nvrm_apply_family(&info, wide, 1);
		CHECK_EQ(info.page_sizes.count, 8);
		/* no architecture, no family: the input is missing */
		info.architecture.reason = NVRM_R_NOT_QUERIED;
		nvrm_apply_family(&info, wide, 1);
		CHECK_EQ(info.family.reason, NVRM_R_INPUT_MISSING);
	}
	/* the production table: every row is reachable by its own
	 * architecture and implementation (a duplicated row would be shadowed),
	 * and an architecture has one default row */
	CHECK(fam_count() >= 7);
	{
		unsigned a, b;

		for (a = 0; a < fam_count(); a++) {
			uint64_t impl = fam_table()[a].impls != NULL ?
			    fam_table()[a].impls[0] : 0x7e;

			CHECK(nvrm_family_match(fam_table(), fam_count(),
			    fam_table()[a].architecture, impl) ==
			    &fam_table()[a]);
			for (b = a + 1; b < fam_count(); b++)
				CHECK(fam_table()[a].architecture !=
				    fam_table()[b].architecture ||
				    fam_table()[a].impls != NULL ||
				    fam_table()[b].impls != NULL);
		}
	}
}

/* ---- board decorators --------------------------------------------------- */

static void
test_decorators(void)
{
	static const nvrm_decorator tab[] = {
		{ "board-a", 0x1111, 0x2222,
		    { { 2, 1 }, { 3, 0 }, { -1, 0 } } },
		{ "board-b", 0x1111, 0x3333, { { -1, 0 } } },
		{ "board-c", 0x1111, 0x2222, { { -1, 0 } } },
		{ "board-d", 0x1111, 0x2222, { { -1, 0 } } },
		{ "board-e", 0x1111, 0x2222, { { -1, 0 } } },
		{ "board-f", 0x1111, 0x2222, { { -1, 0 } } },
		{ NULL, 0, 0, { { -1, 0 } } },
	};
	nvrm_device_info i;
	nvrm_ctx *ctx;

	reset_env();
	/* production table: no board needs a decorator, so none matches */
	ctx = must_enum("discrete");
	CHECK_EQ(info_of(ctx, 0)->ndecorators, 0);
	CHECK(nvrm_decorator_table[0].name == NULL);
	nvrm_close(ctx);

	memset(&i, 0, sizeof(i));
	nvrm_info_init(&i);
	/* subsystem unknown: nothing matches, nothing is decided */
	nvrm_apply_decorators(&i, tab);
	CHECK_EQ(i.ndecorators, 0);
	i.pci_subsystem_vendor.reason = NVRM_R_NONE;
	i.pci_subsystem_vendor.value = 0x1111;
	nvrm_apply_decorators(&i, tab);
	CHECK_EQ(i.ndecorators, 0);	/* device id still unknown */
	i.pci_subsystem_device.reason = NVRM_R_NONE;
	i.pci_subsystem_device.value = 0x2222;
	nvrm_apply_decorators(&i, tab);
	/* matches a, c, d, e up to the limit; b (other device) never */
	CHECK_EQ(i.ndecorators, NVRM_MAX_DECORATORS);
	CHECK_STR(i.decorators[0], "board-a");
	CHECK_STR(i.decorators[1], "board-c");
	/* options are added or overridden, with the board as the source */
	CHECK(NVRM_HAVE(i.caps[2]) && i.caps[2].value == 1);
	CHECK(NVRM_HAVE(i.caps[3]) && i.caps[3].value == 0);
	CHECK(i.caps[2].source == NVRM_S_BOARD);
	/* ... and they never decide support: family stays as the table left it */
	CHECK(!NVRM_HAVE(i.family));
	CHECK(!NVRM_HAVE(i.cls_compute));
	/* a decorator may set every capability: the loop ends on the count */
	{
		static const nvrm_decorator full[] = {
			{ "full", 0x1111, 0x2222, { { 0, 1 }, { 1, 1 }, { 2, 1 },
			    { 3, 1 }, { 4, 1 }, { 5, 1 }, { 6, 1 } } },
			{ NULL, 0, 0, { { -1, 0 } } },
		};

		nvrm_apply_decorators(&i, full);
		CHECK_EQ(i.ndecorators, 1);
		CHECK(NVRM_HAVE(i.caps[6]) && i.caps[6].value == 1);
	}
	/* a row naming a capability that does not exist writes nothing */
	{
		static const nvrm_decorator oob[] = {
			{ "oob", 0x1111, 0x2222, { { NVRM_NCAPS, 1 }, { -1, 0 } } },
			{ NULL, 0, 0, { { -1, 0 } } },
		};

		nvrm_apply_decorators(&i, oob);
		CHECK_EQ(i.ndecorators, 1);
		CHECK_STR(i.decorators[0], "oob");
	}
	/* a different vendor, same device id: no match */
	i.pci_subsystem_vendor.value = 0x9999;
	nvrm_apply_decorators(&i, tab);
	CHECK_EQ(i.ndecorators, 0);
}

/* ---- init, names, fields ------------------------------------------------ */

static void
test_abi_1_0_layout(void)
{
	/* The 1.0 layout (LP64), measured from the header of commit 8702134:
	 * the file lib/libnvrm/include/nvrm/nvrm.h in that commit. */
	/* CPD-OFF -- ABI offset expectations are tabular data. */
	static const struct {
		const char *name;
		size_t got, want;
	} offsets[] = {
		{ "pci_domain", offsetof(nvrm_device_info, pci_domain), 0 },
		{ "pci_bus", offsetof(nvrm_device_info, pci_bus), 16 },
		{ "pci_slot", offsetof(nvrm_device_info, pci_slot), 32 },
		{ "pci_function", offsetof(nvrm_device_info, pci_function), 48 },
		{ "pci_vendor", offsetof(nvrm_device_info, pci_vendor), 64 },
		{ "pci_device", offsetof(nvrm_device_info, pci_device), 80 },
		{ "pci_subsystem_vendor",
		    offsetof(nvrm_device_info, pci_subsystem_vendor), 96 },
		{ "pci_subsystem_device",
		    offsetof(nvrm_device_info, pci_subsystem_device), 112 },
		{ "pci_revision", offsetof(nvrm_device_info, pci_revision), 128 },
		{ "rm_gpu_id", offsetof(nvrm_device_info, rm_gpu_id), 144 },
		{ "uuid", offsetof(nvrm_device_info, uuid), 160 },
		{ "architecture", offsetof(nvrm_device_info, architecture), 264 },
		{ "implementation",
		    offsetof(nvrm_device_info, implementation), 280 },
		{ "chip_id", offsetof(nvrm_device_info, chip_id), 296 },
		{ "sm_version_major",
		    offsetof(nvrm_device_info, sm_version_major), 312 },
		{ "sm_version_minor",
		    offsetof(nvrm_device_info, sm_version_minor), 328 },
		{ "gpc_count", offsetof(nvrm_device_info, gpc_count), 344 },
		{ "tpc_count", offsetof(nvrm_device_info, tpc_count), 360 },
		{ "sm_count", offsetof(nvrm_device_info, sm_count), 376 },
		{ "cls_gpfifo", offsetof(nvrm_device_info, cls_gpfifo), 392 },
		{ "cls_compute", offsetof(nvrm_device_info, cls_compute), 408 },
		{ "cls_eng3d", offsetof(nvrm_device_info, cls_eng3d), 424 },
		{ "cls_copy", offsetof(nvrm_device_info, cls_copy), 440 },
		{ "classes", offsetof(nvrm_device_info, classes), 456 },
		{ "family", offsetof(nvrm_device_info, family), 2072 },
		{ "vram_size", offsetof(nvrm_device_info, vram_size), 2176 },
		{ "bar1_size", offsetof(nvrm_device_info, bar1_size), 2192 },
		{ "max_page_size", offsetof(nvrm_device_info, max_page_size), 2208 },
		{ "numa_node", offsetof(nvrm_device_info, numa_node), 2224 },
		{ "page_sizes", offsetof(nvrm_device_info, page_sizes), 2240 },
		{ "caps", offsetof(nvrm_device_info, caps), 3856 },
		{ "ndecorators", offsetof(nvrm_device_info, ndecorators), 3968 },
		{ "decorators", offsetof(nvrm_device_info, decorators), 3976 },
	};
	/* CPD-ON */
	unsigned i;

	for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
		if (offsets[i].got != offsets[i].want)
			printf("  %s: offset %ju, want %ju\n", offsets[i].name,
			    (uintmax_t)offsets[i].got, (uintmax_t)offsets[i].want);
		CHECK_EQ(offsets[i].got, offsets[i].want);
	}

	/* The 1.1 members follow the complete 1.0 structure, in table order. */
	CHECK_EQ(offsetof(nvrm_device_info, rm_sm_version), 4008);
	CHECK_EQ(offsetof(nvrm_device_info, compute_capability_major), 4024);
	CHECK_EQ(offsetof(nvrm_device_info, compute_capability_minor), 4040);
	CHECK_EQ(offsetof(nvrm_device_info, vbios), 4056);
	CHECK_EQ(offsetof(nvrm_device_info, gsp_firmware),
	    4056 + sizeof(nvrm_version_field));
	/* the members added after NVRM_1.3 follow the version fields */
	CHECK_EQ(offsetof(nvrm_device_info, device_name),
	    offsetof(nvrm_device_info, gsp_firmware) +
	    sizeof(nvrm_version_field));
	/* NVRM_2.3 appended the capabilities the library derives */
	CHECK_EQ(offsetof(nvrm_device_info, lib_caps),
	    offsetof(nvrm_device_info, vram_free) + sizeof(nvrm_u64));
	CHECK_EQ(offsetof(nvrm_device_info, compute_capability_row),
	    offsetof(nvrm_device_info, lib_caps) + NVRM_NLIBCAPS * sizeof(nvrm_u64));
	CHECK_EQ(sizeof(nvrm_device_info), offsetof(nvrm_device_info,
	    sm_version_agrees) + sizeof(nvrm_u64));
}

static void
test_names_and_fields(void)
{
	unsigned i;

	CHECK_STR(nvrm_strerror(NVRM_OK), "success");
	CHECK_STR(nvrm_strerror(NVRM_E_VERSION), "kernel module version mismatch");
	CHECK_STR(nvrm_strerror(-1), "unknown error");
	CHECK_STR(nvrm_strerror(NVRM_E__COUNT), "unknown error");
	CHECK_STR(nvrm_error_id(NVRM_E_NODEV), "no_gpu");
	CHECK_STR(nvrm_error_id(-1), "unknown");
	CHECK_STR(nvrm_error_id(NVRM_E__COUNT), "unknown");
	/* every code has a text and an id, none the fallback, no two alike */
	{
		int i, j;

		for (i = 0; i < NVRM_E__COUNT; i++) {
			CHECK(nvrm_strerror(i) != NULL && nvrm_error_id(i) != NULL);
			if (nvrm_strerror(i) == NULL || nvrm_error_id(i) == NULL)
				continue;
			CHECK(strcmp(nvrm_strerror(i), "unknown error") != 0);
			CHECK(strcmp(nvrm_error_id(i), "unknown") != 0);
			for (j = 0; j < i; j++) {
				CHECK(strcmp(nvrm_strerror(i), nvrm_strerror(j)) != 0);
				CHECK(strcmp(nvrm_error_id(i), nvrm_error_id(j)) != 0);
			}
		}
		CHECK_STR(nvrm_error_id(NVRM_E_DENIED), "denied");
		CHECK_STR(nvrm_error_id(NVRM_E_BUSY), "busy");
		CHECK_STR(nvrm_error_id(NVRM_E_AGAIN), "try_again");
	}
	CHECK_STR(nvrm_reason_id(NVRM_R_NO_NUMA), "no_numa_node");
	CHECK_STR(nvrm_reason_id(-1), "unknown");
	CHECK_STR(nvrm_reason_id(NVRM_R__COUNT), "unknown");
	CHECK_STR(nvrm_reason_text(-1), "unknown reason");
	CHECK_STR(nvrm_reason_text(NVRM_R__COUNT), "unknown reason");
	CHECK(strlen(nvrm_reason_text(NVRM_R_NOT_QUERIED)) > 10);
	CHECK_STR(nvrm_reason_text(NVRM_R_VERSION_INCONSISTENT),
	    "the kernel module version sysctls disagree with its version string");
	CHECK_EQ(nvrm_reason_from_id("version_inconsistent"),
	    NVRM_R_VERSION_INCONSISTENT);
	CHECK_EQ(nvrm_reason_from_id("not_a_reason"), -1);
	CHECK_EQ(nvrm_reason_from_id(NULL), -1);
	/* the documented contract: the NONE id is not a reason a value gives */
	CHECK_EQ(nvrm_reason_from_id(nvrm_reason_id(NVRM_R_NONE)), -1);
	CHECK_STR(nvrm_source_name(NVRM_S_BOARD), "board");
	CHECK_STR(nvrm_source_name(-1), "unknown");
	CHECK_STR(nvrm_source_name(NVRM_S__COUNT), "unknown");
	CHECK(nvrm_cap_name(NVRM_NCAPS_ALL) == NULL);
	/* the capability index is a contract: every index has its name */
	{
		static const char *const want[] = { "dmabuf_export", "ats",
		    "self_hosted", "display_enabled", "soc",
		    "coherent_gpu_memory", "os_device_wc_active", "semaphores",
		    "events" };
		unsigned c;

		/* the names already released keep their index; a flag appended
		 * later adds a name here, it never moves one */
		CHECK(sizeof(want) / sizeof(want[0]) <= NVRM_NCAPS_ALL);
		for (c = 0; c < sizeof(want) / sizeof(want[0]); c++)
			CHECK_STR(nvrm_cap_name(c), want[c]);
	}
	/* every reason and every error has a distinct id and a text */
	for (i = 0; i < NVRM_R__COUNT; i++)
		CHECK(strlen(nvrm_reason_id(i)) > 0 &&
		    strlen(nvrm_reason_text(i)) > 0);
}
