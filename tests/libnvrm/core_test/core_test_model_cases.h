/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test_model_cases.h - 5 test cases: model_ad10x, model_engine, model_injections, ... of core_test.  Included by core_test.c, in order; not a file of its own.
 */

/* The device is its architecture and implementation, as the RM reports them:
 * an AD10x one is made of the fake by saying so. */
static void
inject_ad10x_identity(void)
{
	nvrm_fake_inject_value(NVRM_P_ARCHITECTURE,
	    NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_AD100);
	nvrm_fake_inject_value(NVRM_P_IMPLEMENTATION,
	    NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_AD102);
}

/* The board maker and the PCI subsystem never decide support: two devices
 * that differ only in them are the same family with the same classes and
 * limits. */
static void
test_board_does_not_decide(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	nvrm_device_info first;
	static const struct { uint64_t vendor, device, revision; } boards[] = {
		{ 0x1028, 0x0a5d, 0xa1 }, { 0x1462, 0x5351, 0x01 },
		{ 0xffff, 0xffff, 0xff }, { 0, 0, 0 },
	};
	unsigned b;

	reset_env();
	ctx = must_enum("discrete");
	first = *info_of(ctx, 0);
	nvrm_close(ctx);
	CHECK(NVRM_HAVE(first.family));
	for (b = 0; b < sizeof(boards) / sizeof(boards[0]); b++) {
		reset_env();
		nvrm_fake_inject_value(NVRM_P_PCI_SUBSYSTEM_VENDOR,
		    boards[b].vendor);
		nvrm_fake_inject_value(NVRM_P_PCI_SUBSYSTEM_DEVICE,
		    boards[b].device);
		nvrm_fake_inject_value(NVRM_P_PCI_REVISION, boards[b].revision);
		ctx = must_enum("discrete");
		i = info_of(ctx, 0);
		CHECK_STR(i->family.value, first.family.value);
		CHECK_EQ(i->cls_gpfifo.value, first.cls_gpfifo.value);
		CHECK_EQ(i->cls_compute.value, first.cls_compute.value);
		CHECK_EQ(i->cls_copy.value, first.cls_copy.value);
		CHECK_EQ(i->cls_eng3d.value, first.cls_eng3d.value);
		CHECK_EQ(i->max_blocks_per_mp.value,
		    first.max_blocks_per_mp.value);
		CHECK_EQ(i->max_smem_per_wg.value, first.max_smem_per_wg.value);
		CHECK_EQ(i->sm_smem_sizes.count, first.sm_smem_sizes.count);
		nvrm_close(ctx);
	}
}

/* The AD10x row and the families that have no class of a kind. */
static void
test_model_ad10x(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	static const uint32_t ad10x[] = { 0xc56f, 0xc9c0, 0xc997, 0xc7b5 };
	static const uint32_t ad10x_nocopy[] = { 0xc56f, 0xc9c0, 0xc997 };

	/* the AD10x row: its copy class is the one of the generation before,
	 * so the family reports it available, from the table */
	reset_env();
	nvrm_fake_inject_classes(ad10x, 4);
	inject_ad10x_identity();
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	CHECK_STR(i->family.value, "AD10x");
	CHECK(NVRM_HAVE(i->cls_eng3d));
	CHECK(NVRM_HAVE(i->cls_copy));
	CHECK_EQ(i->cls_copy.value, 0xC7B5);
	CHECK(i->cls_copy.source == NVRM_S_FAMILY);
	nvrm_close(ctx);
	/* an AD10x GPU whose class list lacks the copy class: absent, and not
	 * "the family has none" (that statement would be false) */
	reset_env();
	nvrm_fake_inject_classes(ad10x_nocopy, 3);
	inject_ad10x_identity();
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	CHECK_STR(i->family.value, "AD10x");
	CHECK(!NVRM_HAVE(i->cls_copy));
	CHECK_EQ(i->cls_copy.reason, NVRM_R_CLASS_ABSENT);
	nvrm_close(ctx);
	/* a table row with no class of a kind: the table says so */
	{
		static const nvrm_family row[] = {
			{ .name = "row", .architecture = 1, .cls_gpfifo = 1,
			    .cls_compute = 2, .cls_eng3d = 3 },
		};
		nvrm_device_info info;

		nvrm_info_init(&info);
		info.classes.reason = NVRM_R_NONE;
		info.classes.count = 3;
		info.classes.value[0] = 1;
		info.classes.value[1] = 2;
		info.classes.value[2] = 3;
		info.architecture.reason = NVRM_R_NONE;
		info.architecture.value = 1;
		info.implementation.reason = NVRM_R_NONE;
		nvrm_apply_family(&info, row, 1);
		CHECK(!NVRM_HAVE(info.cls_copy));
		CHECK_EQ(info.cls_copy.reason, NVRM_R_FAMILY_NO_CLASS);
		CHECK(NVRM_HAVE(info.cls_eng3d));
		/* the row has no class of the new kinds, and no value of them */
		CHECK(!NVRM_HAVE(info.cls_eng2d));
		CHECK_EQ(info.cls_eng2d.reason, NVRM_R_FAMILY_NO_CLASS);
		CHECK(!NVRM_HAVE(info.cls_m2mf));
		CHECK(!NVRM_HAVE(info.cls_vdec));
		CHECK(!NVRM_HAVE(info.max_blocks_per_mp));
		CHECK_EQ(info.max_blocks_per_mp.reason, NVRM_R_FAMILY_NO_VALUE);
		CHECK(!NVRM_HAVE(info.max_smem_per_wg));
		CHECK_EQ(info.max_smem_per_wg.reason, NVRM_R_FAMILY_NO_VALUE);
		CHECK(!NVRM_HAVE(info.sm_smem_sizes));
		CHECK_EQ(info.sm_smem_sizes.reason, NVRM_R_FAMILY_NO_VALUE);
	}
}

/* The names, the engine limits, the zcull information and the video
 * memory: what a consumer of the device needs. */
static void
test_model_engine(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;

	/* a GPU the table does not know: no family values and no chipset name */
	reset_env();
	ctx = must_enum("unknown");
	i = info_of(ctx, 0);
	CHECK(!NVRM_HAVE(i->chipset_name));
	CHECK_EQ(i->chipset_name.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK(!NVRM_HAVE(i->cls_eng2d));
	CHECK_EQ(i->cls_eng2d.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK(!NVRM_HAVE(i->cls_m2mf));
	CHECK(!NVRM_HAVE(i->cls_vdec));
	CHECK(!NVRM_HAVE(i->max_blocks_per_mp));
	CHECK_EQ(i->max_blocks_per_mp.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK(!NVRM_HAVE(i->max_smem_per_wg));
	CHECK(!NVRM_HAVE(i->sm_smem_sizes));
	CHECK_EQ(i->sm_smem_sizes.reason, NVRM_R_FAMILY_UNKNOWN);
	nvrm_close(ctx);

	/* the GB100 part: the family that has the inline-to-memory class */
	reset_env();
	ctx = must_enum("gb100");
	i = info_of(ctx, 0);
	CHECK_STR(i->family.value, "GB10x");
	CHECK_STR(i->chipset_name.value, "GB100");
	CHECK_EQ(i->cls_m2mf.value, 0xCD40);
	CHECK_EQ(i->cls_vdec.value, 0xCDB0);
	CHECK_EQ(i->cls_eng2d.value, 0x902D);
	CHECK_EQ(i->max_warps_per_mp.value, 64);
	CHECK_EQ(i->max_blocks_per_mp.value, 32);
	CHECK_EQ(i->max_smem_per_wg.value, 227ULL << 10);
	CHECK_EQ(i->sm_smem_sizes.count, 8);
	nvrm_close(ctx);

	/* the sparse GPU: the zcull information, the cache line and the names
	 * are all missing, and each one says why */
	reset_env();
	ctx = must_enum("sparse");
	i = info_of(ctx, 0);
	{
		const struct absent_value absent[] = {
			{ &i->zcull_width_align_pixels.reason, NVRM_R_RM_FAILED },
			{ &i->nc_flush_granularity.reason,
			    NVRM_R_OS_NOT_REPORTED },
			{ &i->device_name.reason, NVRM_R_RM_FAILED },
			{ &i->chipset_name.reason, NVRM_R_INPUT_MISSING },
			/* no heap and no free memory: the used memory cannot be
			 * computed */
			{ &i->vram_used.reason, NVRM_R_INPUT_MISSING },
		};

		expect_absent(absent, sizeof(absent) / sizeof(absent[0]));
		/* the two values the sparse GPU names no reason for */
		CHECK(!NVRM_HAVE(i->zcull_subregion_header_bytes));
		CHECK(!NVRM_HAVE(i->vram_free));
	}
	nvrm_close(ctx);

	/* an injected cache line size, and an injected failure of the zcull
	 * call and of the cache line */
	reset_env();
	nvrm_fake_inject_atom_size(128, 0);
	ctx = must_enum("discrete");
	CHECK_EQ(info_of(ctx, 0)->nc_flush_granularity.value, 128);
	nvrm_close(ctx);
	reset_env();
	nvrm_fake_inject_zcull_fail(NVRM_R_RM_UNSUPPORTED);
	nvrm_fake_inject_atom_size(128, NVRM_R_OS_NOT_REPORTED);
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	CHECK(!NVRM_HAVE(i->zcull_aliquot_total));
	CHECK_EQ(i->zcull_aliquot_total.reason, NVRM_R_RM_UNSUPPORTED);
	CHECK(!NVRM_HAVE(i->nc_flush_granularity));
	CHECK_EQ(i->nc_flush_granularity.reason, NVRM_R_OS_NOT_REPORTED);
	nvrm_close(ctx);

	/* the heap is there but the free memory is not: the used memory
	 * cannot be computed either */
	reset_env();
	nvrm_fake_inject(NVRM_P_VRAM_FREE, NVRM_R_RM_FAILED);
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	CHECK(!NVRM_HAVE(i->vram_free));
	CHECK(!NVRM_HAVE(i->vram_used));
	CHECK_EQ(i->vram_used.reason, NVRM_R_INPUT_MISSING);
	nvrm_close(ctx);

	/* a heap smaller than the free memory: the answer cannot be right */
	reset_env();
	nvrm_fake_inject_value(NVRM_P_VRAM_HEAP, 1024);
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	CHECK(!NVRM_HAVE(i->vram_used));
	CHECK_EQ(i->vram_used.reason, NVRM_R_VALUE_UNUSABLE);
	CHECK(NVRM_HAVE(i->vram_free));
	nvrm_close(ctx);
}

static const nvrm_device_info *
must_injected_discrete(nvrm_ctx **ctx, int prop, int reason)
{
	reset_env();
	nvrm_fake_inject(prop, reason);
	*ctx = must_enum("discrete");
	return (info_of(*ctx, 0));
}

static void
test_model_injections(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	static const uint32_t no_eng3d[] = { 0xca6f, 0xcec0, 0xcab5 };

	/* GPC mask works but a TPC mask fails part way */
	reset_env();
	nvrm_fake_inject_tpc_fail(1);
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	CHECK(NVRM_HAVE(i->gpc_count));
	CHECK(!NVRM_HAVE(i->tpc_count));
	CHECK_EQ(i->tpc_count.reason, NVRM_R_RM_FAILED);
	CHECK(!NVRM_HAVE(i->sm_count));
	CHECK_EQ(i->sm_count.reason, NVRM_R_INPUT_MISSING);
	nvrm_close(ctx);

	/* the chip id is the sum, not an or, of architecture and implementation */
	reset_env();
	nvrm_fake_inject_value(NVRM_P_ARCHITECTURE, 0x1b3);
	nvrm_fake_inject_value(NVRM_P_IMPLEMENTATION, 3);
	ctx = must_enum("discrete");
	CHECK_EQ(info_of(ctx, 0)->chip_id.value, 0x1b6);
	nvrm_close(ctx);
	/* SM version minor is the low byte only */
	reset_env();
	nvrm_fake_inject_value(NVRM_P_SM_VERSION, 0x0cc5);
	ctx = must_enum("discrete");
	CHECK_EQ(info_of(ctx, 0)->sm_version_minor.value, 0xc5);
	CHECK_EQ(info_of(ctx, 0)->sm_version_major.value, 12);
	/* The architecture table determines compute capability, not raw SM. */
	CHECK_EQ(info_of(ctx, 0)->compute_capability_major.value, 12);
	CHECK_EQ(info_of(ctx, 0)->compute_capability_minor.value, 0);
	nvrm_close(ctx);

	/* A table row needs no raw SM value; its architecture is authoritative. */
	i = must_injected_discrete(&ctx, NVRM_P_SM_VERSION,
	    NVRM_R_RM_UNSUPPORTED);
	CHECK(!NVRM_HAVE(i->rm_sm_version));
	CHECK_EQ(i->rm_sm_version.reason, NVRM_R_RM_UNSUPPORTED);
	CHECK(NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.value, 12);
	CHECK_EQ(i->compute_capability_minor.value, 0);
	nvrm_close(ctx);

	/* A raw SM value cannot replace a missing architecture table key. */
	i = must_injected_discrete(&ctx, NVRM_P_ARCHITECTURE, NVRM_R_RM_FAILED);
	CHECK(!NVRM_HAVE(i->architecture));
	CHECK(NVRM_HAVE(i->rm_sm_version));
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.reason, NVRM_R_INPUT_MISSING);
	CHECK(!NVRM_HAVE(i->compute_capability_minor));
	CHECK_EQ(i->compute_capability_minor.reason, NVRM_R_INPUT_MISSING);
	nvrm_close(ctx);

	/* implementation unknown: the chip id cannot be derived */
	i = must_injected_discrete(&ctx, NVRM_P_IMPLEMENTATION, NVRM_R_RM_FAILED);
	CHECK(NVRM_HAVE(i->architecture));
	CHECK(!NVRM_HAVE(i->chip_id));
	CHECK_EQ(i->chip_id.reason, NVRM_R_INPUT_MISSING);
	nvrm_close(ctx);

	/* SM per TPC fails: TPCs known, SMs not */
	i = must_injected_discrete(&ctx, NVRM_P_SM_PER_TPC, NVRM_R_RM_FAILED);
	CHECK(NVRM_HAVE(i->tpc_count));
	CHECK(!NVRM_HAVE(i->sm_count));
	CHECK_EQ(i->sm_count.reason, NVRM_R_RM_FAILED);
	nvrm_close(ctx);

	/* the RM cannot say the largest page size: no page size list */
	i = must_injected_discrete(&ctx, NVRM_P_MAX_PAGE_SIZE,
	    NVRM_R_RM_UNSUPPORTED);
	CHECK(NVRM_HAVE(i->family));
	CHECK(!NVRM_HAVE(i->page_sizes));
	CHECK_EQ(i->page_sizes.reason, NVRM_R_INPUT_MISSING);
	nvrm_close(ctx);

	/* UUID query fails */
	reset_env();
	nvrm_fake_inject_uuid_fail(NVRM_R_RM_FAILED);
	ctx = must_enum("discrete");
	CHECK(!NVRM_HAVE(info_of(ctx, 0)->uuid));
	nvrm_close(ctx);

	/* the family's key classes are there but 3D is not: class_absent */
	reset_env();
	nvrm_fake_inject_classes(no_eng3d, 3);
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	CHECK(NVRM_HAVE(i->cls_compute));
	CHECK(!NVRM_HAVE(i->cls_eng3d));
	CHECK_EQ(i->cls_eng3d.reason, NVRM_R_CLASS_ABSENT);
	CHECK(NVRM_HAVE(i->cls_copy));
	nvrm_close(ctx);

	test_model_ad10x();
	test_board_does_not_decide();
	reset_env();
}

static void
check_compute_capability(uint64_t architecture, uint64_t implementation,
    uint32_t major, uint32_t minor)
{
	uint32_t got_major = 99, got_minor = 99;

	CHECK_EQ(nvrm_compute_capability_for(architecture, implementation,
	    &got_major, &got_minor), 1);
	CHECK_EQ(got_major, major);
	CHECK_EQ(got_minor, minor);
}

static void
test_compute_capability_table(void)
{
	static const uint64_t ga86[] = { 2, 3, 4, 6, 7 };
	static const uint64_t gb120[] = { 2, 3, 5, 6, 7 };
	uint32_t major = 88, minor = 77;
	unsigned i;

	check_compute_capability(0x160, 0, 7, 5);
	check_compute_capability(0x160, 0xff, 7, 5);
	check_compute_capability(0x170, 0, 8, 0);
	for (i = 0; i < sizeof(ga86) / sizeof(ga86[0]); i++)
		check_compute_capability(0x170, ga86[i], 8, 6);
	check_compute_capability(0x170, 0x0b, 8, 7);
	check_compute_capability(0x190, 0, 8, 9);
	check_compute_capability(0x190, 0xff, 8, 9);
	check_compute_capability(0x180, 0, 9, 0);
	check_compute_capability(0x180, 1, 9, 0);
	check_compute_capability(0x1a0, 0, 10, 0);
	check_compute_capability(0x1a0, 2, 10, 0);
	for (i = 0; i < sizeof(gb120) / sizeof(gb120[0]); i++)
		check_compute_capability(0x1b0, gb120[i], 12, 0);
	check_compute_capability(0x1b0, 0x0b, 12, 1);
	CHECK_EQ(nvrm_compute_capability_for(0x1b0, 0x0c, &major, &minor), 0);
	CHECK_EQ(major, 88);
	CHECK_EQ(minor, 77);
	CHECK_EQ(nvrm_compute_capability_for(0xfff0, 1, &major, &minor), 0);
}

/*
 * The rows of the chip family table are told apart by the compute class;
 * only the rows of one chip family share its name.
 */
static void
test_family_names(void)
{
	unsigned i, j, nga100 = 0;

	for (i = 0; i < fam_count(); i++) {
		CHECK(fam_table()[i].name != NULL);
		/* the compute class is the key of a row: it is unique */
		for (j = i + 1; j < fam_count(); j++)
			CHECK(fam_table()[i].cls_compute !=
			    fam_table()[j].cls_compute);
		/* a name is shared only by the rows of one family: the GA100
		 * row is a profile of the GA10x family and is named so */
		for (j = i + 1; j < fam_count(); j++)
			if (strcmp(fam_table()[i].name,
			    fam_table()[j].name) == 0)
				CHECK_STR(fam_table()[i].name, "GA10x");
		if (fam_table()[i].cls_compute == 0xC6C0) {
			nga100++;
			CHECK_STR(fam_table()[i].name, "GA10x");
		}
	}
	CHECK_EQ(nga100, 1);
}
