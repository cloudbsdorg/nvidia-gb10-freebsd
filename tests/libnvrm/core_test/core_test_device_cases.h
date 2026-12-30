/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Device model and accessors. Included by core_test.c.
 */

enum { TEST_RM_DEVICE_INSTANCE = 7 };

static const nvrm_gpu *unmapped_gpu;

static bool
test_provider_rm_instance(const nvrm_gpu *gpu, uint32_t *instance)
{
	/* A provider may map one device and not another. */
	if (gpu == unmapped_gpu)
		return (false);
	*instance = TEST_RM_DEVICE_INSTANCE;
	return (true);
}

static void
test_device_rm_instance(void)
{
	nvrm_backend_ops provider;
	nvrm_ctx *ctx;
	nvrm_device *dev, *other;
	uint32_t instance = UINT32_MAX;

	reset_env();
	ctx = must_enum("discrete,sparse");
	dev = nvrm_device_get(ctx, 0);
	other = nvrm_device_get(ctx, 1);
	CHECK(dev != NULL && other != NULL);
	CHECK(!nvrm_device_rm_instance(dev, &instance));
	CHECK_EQ(instance, UINT32_MAX);

	provider = *ctx->ops;
	provider.gpu_rm_instance = test_provider_rm_instance;
	ctx->ops = &provider;
	unmapped_gpu = other->gpu;
	CHECK(nvrm_device_rm_instance(dev, &instance));
	CHECK_EQ(instance, TEST_RM_DEVICE_INSTANCE);
	instance = UINT32_MAX;
	CHECK(!nvrm_device_rm_instance(other, &instance));
	CHECK_EQ(instance, UINT32_MAX);
	CHECK(!nvrm_device_rm_instance(dev, NULL));
	unmapped_gpu = NULL;
	nvrm_close(ctx);
}

static unsigned
check_source_label(const char *name, int source, const source_group *groups,
    size_t ngroups)
{
	unsigned hits = 0;
	size_t g, n;

	for (g = 0; g < ngroups; g++) {
		for (n = 0; n < groups[g].count; n++) {
			if (strcmp(groups[g].names[n], name) != 0)
				continue;
			hits++;
			if (groups[g].source != source)
				printf("  %s: source %s, want %s\n", name,
				    nvrm_source_name(source),
				    nvrm_source_name(groups[g].source));
			CHECK_EQ(source, groups[g].source);
		}
	}
	CHECK_EQ(hits, 1);	/* a value with no pinned label */
	return (hits);
}

static void
check_source_labels(const nvrm_device_info *i)
{
	unsigned f, c, matched = 0, rows = 0;

	for (f = 0; f < nvrm_nfields; f++) {
		const char *b = (const char *)i + nvrm_fields[f].offset;
		int src = nvrm_fields[f].kind == NVRM_K_U64 ?
		    ((const nvrm_u64 *)b)->source :
		    nvrm_fields[f].kind == NVRM_K_STR ?
		    ((const nvrm_str *)b)->source :
		    nvrm_fields[f].kind == NVRM_K_LIST ?
		    ((const nvrm_list *)b)->source :
		    ((const nvrm_version_field *)b)->source;

		matched += check_source_label(nvrm_fields[f].name, src,
		    field_sources, SOURCE_COUNT(field_sources));
	}
	CHECK_EQ(matched, nvrm_nfields);
	CHECK_EQ(SOURCE_COUNT(field_os) + SOURCE_COUNT(field_os_new) +
	    SOURCE_COUNT(field_rm) + SOURCE_COUNT(field_derived) +
	    SOURCE_COUNT(field_family), nvrm_nfields);
	/* Capability names, not positions, pin the labels of appended flags. */
	for (c = 0; c < NVRM_NCAPS; c++)
		rows += check_source_label(nvrm_cap_name(c), i->caps[c].source,
		    cap_sources, SOURCE_COUNT(cap_sources));
	CHECK_EQ(rows, NVRM_NCAPS);
	CHECK_EQ(SOURCE_COUNT(cap_rm) + SOURCE_COUNT(cap_os), NVRM_NCAPS);
}

static void
test_device_versions(void)
{
	static const uint32_t vbios[] = { 0x96, 0x06, 0x1e, 0x00, 0x4a };
	static const uint32_t vbios_unified[] = { 0x97, 0x06, 0x1e, 0x00, 0x4a };
	static const uint32_t gsp[] = { 580, 178, 4 };
	nvrm_ctx *ctx;
	const nvrm_device_info *info;
	char *buf = NULL;
	size_t len = 0;
	FILE *fp;

	reset_env();
	ctx = must_enum("discrete");
	info = info_of(ctx, 0);
	t_check_version_field(info, "vbios", "96.06.1e.00.4a", vbios, 5);
	t_check_version_field(info, "gsp_firmware", "580.178.04", gsp, 3);
	fp = open_memstream(&buf, &len);
	CHECK_EQ(nvrm_json_device(nvrm_device_get(ctx, 0), fp), 0);
	fflush(fp);
	CHECK(strstr(buf, "\"versions\":{\"vbios\":{\"available\":true,"
	    "\"string\":\"96.06.1e.00.4a\",\"major\":150,\"minor\":6,"
	    "\"patch\":30,\"parts\":[150,6,30,0,74],\"source\":\"rm\"},"
	    "\"gsp_firmware\":{\"available\":true,"
	    "\"string\":\"580.178.04\",\"major\":580,\"minor\":178,"
	    "\"patch\":4,\"parts\":[580,178,4],\"source\":\"rm\"}}") != NULL);
	fclose(fp);
	free(buf);
	nvrm_close(ctx);

	ctx = must_enum("unified");
	t_check_version_field(info_of(ctx, 0), "vbios", "97.06.1e.00.4a",
	    vbios_unified, 5);
	t_check_version_field(info_of(ctx, 0), "gsp_firmware", "580.178.04",
	    gsp, 3);
	nvrm_close(ctx);

	ctx = must_enum("sparse");
	info = info_of(ctx, 0);
	t_check_unavailable_version_field(info, "vbios", "",
	    "rm_control_failed");
	t_check_unavailable_version_field(info, "gsp_firmware", "",
	    "rm_not_supported");
	buf = NULL;
	len = 0;
	fp = open_memstream(&buf, &len);
	CHECK_EQ(nvrm_json_device(nvrm_device_get(ctx, 0), fp), 0);
	fflush(fp);
	CHECK(strstr(buf, "\"vbios\":{\"available\":false,\"string\":\"\","
	    "\"reason_id\":\"rm_control_failed\"") != NULL);
	CHECK(strstr(buf, "\"gsp_firmware\":{\"available\":false,"
	    "\"string\":\"\",\"reason_id\":\"rm_not_supported\"") != NULL);
	fclose(fp);
	free(buf);
	nvrm_close(ctx);
}

static void
test_model_discrete(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;

	reset_env();
	ctx = must_enum("discrete");
	i = info_of(ctx, 0);
	t_check_common_device(i);
	CHECK_EQ(i->architecture.value, 0x1b0);
	CHECK_EQ(i->implementation.value, 6);
	CHECK(i->chip_id.source == NVRM_S_DERIVED);
	CHECK_EQ(i->sm_version_major.value, 10);
	CHECK_EQ(i->sm_version_minor.value, 4);
	CHECK_EQ(i->rm_sm_version.value, 0x0a04);
	CHECK_EQ(i->compute_capability_major.value, 12);
	CHECK_EQ(i->compute_capability_minor.value, 0);
	CHECK_EQ(i->bar1_size.value, 16ULL << 30);
	CHECK_STR(i->uuid.value, "GPU-00000000-0000-4000-8000-0000000000a1");
	CHECK(i->family.source == NVRM_S_FAMILY);
	CHECK_EQ(i->cls_gpfifo.value, 0xCA6F);
	CHECK_EQ(i->cls_compute.value, 0xCEC0);
	CHECK_EQ(i->cls_eng3d.value, 0xCE97);
	CHECK_EQ(i->cls_copy.value, 0xCAB5);
	/* the chip family, never an architecture name */
	CHECK_STR(i->family.value, "GB20x");
	/* the chipset the architecture and the implementation name */
	CHECK_STR(i->chipset_name.value, "GB206");
	CHECK(i->chipset_name.source == NVRM_S_DERIVED);
	/* the marketing name of the GPU */
	CHECK_STR(i->device_name.value, "NVIDIA Test Graphics Adapter");
	CHECK(i->device_name.source == NVRM_S_RM);
	/* the engine limits */
	CHECK_EQ(i->mp_per_tpc.value, 2);
	CHECK_EQ(i->max_warps_per_mp.value, 48);
	CHECK_EQ(i->max_blocks_per_mp.value, 24);
	CHECK(i->max_blocks_per_mp.source == NVRM_S_FAMILY);
	CHECK_EQ(i->cls_eng2d.value, 0x902D);
	CHECK_EQ(i->cls_vdec.value, 0xCEB0);
	/* this family has no inline-to-memory class: said, not guessed */
	CHECK(!NVRM_HAVE(i->cls_m2mf));
	CHECK_EQ(i->cls_m2mf.reason, NVRM_R_FAMILY_NO_CLASS);
	/* the shared memory */
	CHECK_EQ(i->max_smem_per_wg.value, 99ULL << 10);
	CHECK_EQ(i->sm_smem_sizes.count, 5);
	CHECK_EQ(i->sm_smem_sizes.value[0], 8ULL << 10);
	CHECK_EQ(i->sm_smem_sizes.value[4], 100ULL << 10);
	/* the host's cache line and the zcull information */
	CHECK_EQ(i->nc_flush_granularity.value, 64);
	CHECK(i->nc_flush_granularity.source == NVRM_S_OS);
	CHECK_EQ(i->zcull_width_align_pixels.value, 64);
	CHECK_EQ(i->zcull_height_align_pixels.value, 32);
	CHECK_EQ(i->zcull_aliquot_total.value, 1024);
	CHECK_EQ(i->zcull_region_multiplier.value, 64);
	CHECK_EQ(i->zcull_region_header_bytes.value, 32);
	CHECK_EQ(i->zcull_subregion_header_bytes.value, 16);
	/* the video memory in use and still free */
	CHECK_EQ(i->vram_free.value, 12ULL << 30);
	CHECK_EQ(i->vram_used.value, 4ULL << 30);
	CHECK(i->vram_used.source == NVRM_S_DERIVED);
	CHECK_EQ(i->classes.count, 9);
	CHECK_EQ(i->page_sizes.count, 4);	/* 4K 64K 2M 512M under cap */
	CHECK_EQ(i->page_sizes.value[3], 512ULL << 20);
	/* no NUMA node: unavailable with the reason, not a made-up -1 */
	CHECK(!NVRM_HAVE(i->numa_node));
	CHECK_EQ(i->numa_node.reason, NVRM_R_NO_NUMA);
	/* capabilities: stable index, name, per-flag availability */
	CHECK(NVRM_HAVE(i->caps[0]) && i->caps[0].value == 1);
	CHECK(NVRM_HAVE(i->caps[3]) && i->caps[3].value == 1);
	CHECK(NVRM_HAVE(i->caps[1]) && i->caps[1].value == 0);
	CHECK(!NVRM_HAVE(i->caps[6]));
	CHECK_EQ(i->caps[6].reason, NVRM_R_OS_NOT_REPORTED);
	CHECK_EQ(i->ndecorators, 0);
	check_source_labels(i);
	/* a refresh gives the same answer */
	CHECK_EQ(nvrm_device_refresh(nvrm_device_get(ctx, 0)), NVRM_OK);
	CHECK_EQ(info_of(ctx, 0)->sm_count.value, 36);
	CHECK_STR(nvrm_rm_running_version(ctx)->value, NVRM_RM_VERSION);
	nvrm_close(ctx);
}

static void
test_model_unified(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;

	reset_env();
	ctx = must_enum("unified");
	i = info_of(ctx, 0);
	CHECK_EQ(i->chip_id.value, 0x1bb);
	CHECK_EQ(i->sm_version_major.value, 12);
	CHECK_EQ(i->sm_version_minor.value, 1);
	CHECK_EQ(i->rm_sm_version.value, 0x0c01);
	CHECK_EQ(i->compute_capability_major.value, 12);
	CHECK_EQ(i->compute_capability_minor.value, 1);
	/* VRAM is available and zero on a unified-memory part */
	CHECK(NVRM_HAVE(i->vram_size));
	CHECK_EQ(i->vram_size.value, 0);
	CHECK_EQ(i->tpc_count.value, 17);
	CHECK_EQ(i->sm_count.value, 34);
	CHECK(NVRM_HAVE(i->numa_node));
	CHECK_EQ(i->numa_node.value, 0);
	CHECK_EQ(i->page_sizes.count, 3);	/* the 512M page is above max */
	CHECK_EQ(i->page_sizes.value[2], 2ULL << 20);
	CHECK(i->caps[4].value == 1 && i->caps[5].value == 1);
	CHECK(NVRM_HAVE(i->caps[6]) && i->caps[6].value == 1);
	CHECK(i->caps[6].source == NVRM_S_OS);
	nvrm_close(ctx);
}

static void
test_model_altra(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;

	reset_env();
	ctx = must_enum("altra");
	i = info_of(ctx, 0);
	CHECK_EQ(i->chip_id.value, 0x1b6);
	/* a 256 MiB BAR, and the OS layer reports that write-combining is
	 * Device-nGnRE (capability 6 is 1): the value 1 does not mean that
	 * CPU maps allow any access */
	CHECK(NVRM_HAVE(i->bar1_size));
	CHECK_EQ(i->bar1_size.value, 256ULL << 20);
	CHECK(NVRM_HAVE(i->caps[6]) && i->caps[6].value == 1);
	CHECK(i->caps[6].source == NVRM_S_OS);
	CHECK(i->caps[4].value == 0);	/* not a SoC */
	/* what the memory rule makes of it: video memory is mapped as
	 * Device memory (aligned 1, 2, 4 and 8 byte accesses only) on an arm64
	 * host, and write-combined on any other */
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_VIDMEM, NVRM_COH_WC, HOST_ARM64,
	    &i->caps[6]), NVRM_ATTR_DEVICE);
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_VIDMEM, NVRM_COH_WC, HOST_AMD64,
	    &i->caps[6]), NVRM_ATTR_WC);
	nvrm_close(ctx);
}

static void
test_model_unknown_and_sparse(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	unsigned c;

	reset_env();
	/* a GPU the table does not know: reported, family values unavailable */
	ctx = must_enum("unknown");
	i = info_of(ctx, 0);
	CHECK_EQ(i->architecture.value, 0xfff0);
	CHECK(!NVRM_HAVE(i->family));
	CHECK_EQ(i->family.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK(!NVRM_HAVE(i->cls_gpfifo) && !NVRM_HAVE(i->cls_compute));
	CHECK(!NVRM_HAVE(i->cls_eng3d) && !NVRM_HAVE(i->cls_copy));
	CHECK(!NVRM_HAVE(i->page_sizes));
	/* every value the family supplies says family_unknown (not another
	 * reason), and each one is checked by itself */
	CHECK_EQ(i->cls_gpfifo.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK_EQ(i->cls_compute.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK_EQ(i->cls_eng3d.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK_EQ(i->cls_copy.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK_EQ(i->page_sizes.reason, NVRM_R_FAMILY_UNKNOWN);
	/* the source of a value that is not there */
	CHECK_EQ(i->sm_smem_sizes.source, NVRM_S_FAMILY);
	CHECK_STR(nvrm_reason_id(i->cls_gpfifo.reason), "family_unknown");
	CHECK_STR(nvrm_reason_id(i->cls_copy.reason), "family_unknown");
	/* With no architecture/implementation row, raw RM bytes are not CUDA. */
	CHECK_EQ(i->sm_version_major.value, 13);
	CHECK_EQ(i->sm_version_minor.value, 2);
	CHECK_EQ(i->rm_sm_version.value, 0x0d02);
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK(!NVRM_HAVE(i->compute_capability_minor));
	CHECK_EQ(i->compute_capability_minor.reason, NVRM_R_FAMILY_UNKNOWN);
	CHECK(NVRM_HAVE(i->classes));
	nvrm_close(ctx);

	/* GB20C has no row of its own: its card answers 0x0a04, which the GB206
	 * row of the same architecture answers, so it takes that row's 12.0
	 * (source sm_version); the code is the key, never the number. */
	ctx = must_enum("untabled");
	i = info_of(ctx, 0);
	CHECK_EQ(i->architecture.value, 0x1b0);
	CHECK_EQ(i->implementation.value, 0x0c);
	CHECK_EQ(i->sm_version_major.value, 10);
	CHECK_EQ(i->sm_version_minor.value, 4);
	CHECK_EQ(i->rm_sm_version.value, 0x0a04);
	CHECK_EQ(i->compute_capability_major.value, 12);
	CHECK_EQ(i->compute_capability_minor.value, 0);
	CHECK_EQ(i->compute_capability_major.source, NVRM_S_SM_VERSION);
	nvrm_close(ctx);

	/* With no table row the reason is family_unknown whatever the raw code
	 * is: the table does not read it (zero here). */
	reset_env();
	nvrm_fake_inject_value(NVRM_P_SM_VERSION, 0);
	ctx = must_enum("unknown");
	i = info_of(ctx, 0);
	{
		const struct absent_value absent[] = {
			{ &i->sm_version_major.reason, NVRM_R_RM_UNSUPPORTED },
			{ &i->sm_version_minor.reason, -1 },
			{ &i->rm_sm_version.reason, NVRM_R_RM_UNSUPPORTED },
			{ &i->compute_capability_major.reason,
			    NVRM_R_FAMILY_UNKNOWN },
			{ &i->compute_capability_minor.reason,
			    NVRM_R_FAMILY_UNKNOWN },
		};

		expect_absent(absent, sizeof(absent) / sizeof(absent[0]));
	}
	nvrm_close(ctx);

	/* everything missing: every value says why, nothing is a fake zero */
	ctx = must_enum("sparse");
	i = info_of(ctx, 0);
	CHECK(!NVRM_HAVE(i->pci_vendor));
	CHECK_EQ(i->pci_vendor.reason, NVRM_R_OS_NOT_REPORTED);
	CHECK(!NVRM_HAVE(i->chip_id));
	CHECK_EQ(i->chip_id.reason, NVRM_R_INPUT_MISSING);
	CHECK(!NVRM_HAVE(i->gpc_count));
	CHECK(!NVRM_HAVE(i->tpc_count));
	CHECK_EQ(i->tpc_count.reason, NVRM_R_INPUT_MISSING);
	CHECK(!NVRM_HAVE(i->sm_count));
	CHECK(!NVRM_HAVE(i->classes));
	CHECK(!NVRM_HAVE(i->uuid));
	CHECK(!NVRM_HAVE(i->family));
	CHECK_EQ(i->family.reason, NVRM_R_INPUT_MISSING);
	CHECK(!NVRM_HAVE(i->compute_capability_major));
	CHECK_EQ(i->compute_capability_major.reason, NVRM_R_INPUT_MISSING);
	CHECK(!NVRM_HAVE(i->compute_capability_minor));
	CHECK_EQ(i->compute_capability_minor.reason, NVRM_R_INPUT_MISSING);
	CHECK_EQ(i->page_sizes.reason, NVRM_R_INPUT_MISSING);
	CHECK(!NVRM_HAVE(i->vram_size));
	for (c = 0; c < NVRM_NCAPS; c++) {
		CHECK(!NVRM_HAVE(i->caps[c]));
		CHECK_EQ(i->caps[c].value, 0);
	}
	nvrm_close(ctx);
}
