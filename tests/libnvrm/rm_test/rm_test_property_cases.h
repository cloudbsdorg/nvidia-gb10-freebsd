/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_test_property_cases.h - 5 test cases: property_failures, alloc_and_real_calls, least_privilege, ... of rm_test.  Included by rm_test.c, in order; not a file of its own.
 */

/* #lizard forgives -- one block per RM control that can fail, kept flat on purpose */
static void
test_property_failures(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	char err[300];
	int rc;

	/* each RM control that fails makes only its own values unavailable;
	 * "not supported" and "failed" are told apart */
	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_BUS_GET_PCI_INFO;
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	ctx = enum_rm(&rc, err, sizeof(err));
	i = info0(ctx);
	CHECK(!NVRM_HAVE(i->pci_subsystem_vendor));
	CHECK_EQ(i->pci_subsystem_vendor.reason, NVRM_R_RM_UNSUPPORTED);
	CHECK(NVRM_HAVE(i->pci_vendor));		/* OS layer value is fine */
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_MC_GET_ARCH_INFO;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	i = info0(ctx);
	CHECK_EQ(i->architecture.reason, NVRM_R_RM_FAILED);
	CHECK_EQ(i->chip_id.reason, NVRM_R_INPUT_MISSING);
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_GR_GET_INFO_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	i = info0(ctx);
	CHECK(!NVRM_HAVE(i->sm_version_major) && !NVRM_HAVE(i->sm_count));
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_GR_GET_GPC_MASK;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->gpc_count));
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_GR_GET_TPC_MASK;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->tpc_count));
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_FB_GET_INFO_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->vram_size));
	CHECK(!NVRM_HAVE(info0(ctx)->bar1_size));
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_GPU_GET_MAX_SUPPORTED_PAGE_SIZE;
	K.fail_ctl_status = NV_ERR_NOT_SUPPORTED;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->max_page_size));
	CHECK(!NVRM_HAVE(info0(ctx)->page_sizes));
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_GPU_GET_GID_INFO;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->uuid));
	CHECK_STR(info0(ctx)->uuid.value, "");
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV0080_CTRL_CMD_GPU_GET_CLASSLIST_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->classes));
	/* the family is the device's own (its architecture and implementation),
	 * and with no class list none of its classes is known to be there */
	CHECK(NVRM_HAVE(info0(ctx)->family));
	CHECK(!NVRM_HAVE(info0(ctx)->cls_gpfifo));
	nvrm_close(ctx);

	/* the PCI id layout is not the assumed one: the subsystem ids are
	 * withheld instead of being reported swapped */
	reset_kernel();
	K.swap_pci = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	i = info0(ctx);
	CHECK(!NVRM_HAVE(i->pci_subsystem_vendor));
	CHECK_EQ(i->pci_subsystem_vendor.reason, NVRM_R_VALUE_UNUSABLE);
	CHECK(!NVRM_HAVE(i->pci_subsystem_device));
	CHECK(!NVRM_HAVE(i->pci_revision));
	CHECK(NVRM_HAVE(i->pci_vendor));
	nvrm_close(ctx);

	/* only the vendor half of pciDeviceId disagrees with the card list */
	reset_kernel();
	K.bad_pci_vendor = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->pci_subsystem_vendor));
	nvrm_close(ctx);

	/* only the device half of pciDeviceId disagrees with the card list */
	reset_kernel();
	K.bad_pci_device = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->pci_subsystem_vendor));
	nvrm_close(ctx);

	/* a class list longer than the control holds is refused, not cut */
	reset_kernel();
	K.classes_over = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->classes));
	CHECK_EQ(info0(ctx)->classes.reason, NVRM_R_VALUE_UNUSABLE);
	nvrm_close(ctx);

	/* one rejected GPU info index loses one flag, not the others */
	reset_kernel();
	K.gpu_info_fail_index = NV2080_CTRL_GPU_INFO_INDEX_GPU_ATS_CAPABILITY;
	ctx = enum_rm(&rc, err, sizeof(err));
	i = info0(ctx);
	CHECK(!NVRM_HAVE(i->caps[1]));
	CHECK_EQ(i->caps[1].reason, NVRM_R_RM_UNSUPPORTED);
	CHECK(NVRM_HAVE(i->caps[0]) && NVRM_HAVE(i->caps[2]));
	nvrm_close(ctx);

	/* coherent memory mode rejected */
	reset_kernel();
	K.gpu_info_fail_index = NV2080_CTRL_GPU_INFO_INDEX_COHERENT_GPU_MEMORY_MODE;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->caps[5]));
	nvrm_close(ctx);

	/* ID_INFO fails after attach (NUMA and SoC): both unavailable */
	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	K.fail_ctl_cmd = NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	nvrm_device_refresh(nvrm_device_get(ctx, 0));
	CHECK(!NVRM_HAVE(info0(ctx)->numa_node));
	CHECK_EQ(info0(ctx)->numa_node.reason, NVRM_R_RM_FAILED);
	CHECK(!NVRM_HAVE(info0(ctx)->caps[4]));
	nvrm_close(ctx);

	/* the sysctl is missing or answers with the wrong length */
	reset_kernel();
	K.fn_wc = -1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(info0(ctx)->caps[6].reason, NVRM_R_OS_NOT_REPORTED);
	nvrm_close(ctx);
	reset_kernel();
	K.fn_wc_short = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(info0(ctx)->caps[6].reason, NVRM_R_OS_NOT_REPORTED);
	nvrm_close(ctx);
	reset_kernel();
	K.fn_wc = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(NVRM_HAVE(info0(ctx)->caps[6]) && info0(ctx)->caps[6].value == 0);
	nvrm_close(ctx);

	/* an ioctl that fails outright is a failed system call, not an RM
	 * error, and a refresh says so */
	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	K.fail_ioctl_nr = NV_ESC_RM_CONTROL;
	CHECK_EQ(nvrm_device_refresh(nvrm_device_get(ctx, 0)), NVRM_E_IO);
	CHECK(!NVRM_HAVE(info0(ctx)->architecture));
	CHECK_EQ(info0(ctx)->architecture.reason, NVRM_R_OS_CALL_FAILED);
	CHECK_EQ(nvrm_device_refresh(nvrm_device_get(ctx, 0)), NVRM_E_IO);
	K.fail_ioctl_nr = -1;
	nvrm_close(ctx);
	CHECK_EQ(K.nlive, 0);
	CHECK_EQ(K.bad, 0);
}

static void
test_alloc_and_real_calls(void)
{
	const nvrm_backend_ops *o = &nvrm_backend_rm_ops;
	nvrm_backend *be;
	nvrm_gpu *g;
	nvrm_ctx *ctx;
	nvrm_enum_opts opt = { "rm" };
	char err[200], buf[64];
	uint32_t ids[1];
	unsigned n;
	size_t len;
	int fd;

	/* out of memory: the backend, then the GPU (the client is freed) */
	reset_kernel();
	calloc_calls = 0;
	calloc_fail_at = 2;			/* ctx is 1, the backend is 2 */
	CHECK_EQ(nvrm_enumerate(&ctx, &opt, err, sizeof(err)), NVRM_E_NOMEM);
	CHECK_EQ(K.nalloc, 0);
	calloc_calls = 0;
	calloc_fail_at = 3;			/* ... and the GPU is 3 */
	CHECK_EQ(nvrm_enumerate(&ctx, &opt, err, sizeof(err)), NVRM_E_NOMEM);
	CHECK_EQ(K.nlive, 0);
	calloc_fail_at = 0;

	/* ioctl errors on alloc and on free */
	reset_kernel();
	K.fail_ioctl_nr = NV_ESC_RM_ALLOC;
	CHECK_EQ(nvrm_enumerate(&ctx, &opt, err, sizeof(err)), NVRM_E_IO);
	reset_kernel();
	CHECK_EQ(nvrm_enumerate(&ctx, &opt, err, sizeof(err)), NVRM_OK);
	K.fail_ioctl_nr = NV_ESC_RM_FREE;
	nvrm_close(ctx);			/* frees fail; close still ends */
	CHECK(K.nlive > 0);

	/* the room limit on the probed list: two GPUs, room for one; the
	 * kernel accepts the prefix and sees no bad request */
	reset_kernel();
	K.ngpus = 2;
	CHECK_EQ(o->open(&be, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(o->list_gpus(be, ids, 1, &n, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(n, 1);
	CHECK_EQ(K.bad, 0);
	CHECK_EQ(o->gpu_open(be, ids[0], &g, err, sizeof(err)), NVRM_OK);
	o->gpu_close(g);
	o->close(be);

	/* the real system call wrappers, on harmless targets */
	fd = nvrm_rm_real_sys.open("/dev/null", O_RDWR);
	CHECK(fd >= 0);
	CHECK_EQ(nvrm_rm_real_sys.close(fd), 0);
	{
		int pp[2], avail;

		CHECK_EQ(pipe(pp), 0);
		CHECK_EQ(nvrm_rm_real_sys.ioctl(pp[0], FIONREAD, &avail), 0);
		nvrm_rm_real_sys.close(pp[0]);
		nvrm_rm_real_sys.close(pp[1]);
	}
	len = sizeof(buf);
	CHECK_EQ(nvrm_rm_real_sys.sysctlbyname("kern.ostype", buf, &len), 0);
	CHECK_STR(buf, "FreeBSD");
	CHECK_EQ(nvrm_rm_real_sys.access("/dev/null"), 0);
	CHECK(nvrm_rm_real_sys.access("/dev/no-such-device-nvrm") != 0);
}

static void
test_least_privilege(void)
{
	nvrm_enum_opts o = { "rm" };		/* the default */
	nvrm_enum_opts full = { .backend = "rm", .flags = NVRM_ENUM_ALLOW_ALLOC };	/* explicit opt-in */
	nvrm_ctx *ctx;
	char err[200];

	reset_kernel();
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_device_refresh(nvrm_device_get(ctx, 0)), NVRM_OK);
	nvrm_close(ctx);
	CHECK_EQ(K.nlive, 0);
	CHECK_EQ(nvrm_enumerate(&ctx, &full, err, sizeof(err)), NVRM_OK);
	nvrm_close(ctx);
	CHECK_EQ(K.nlive, 0);
}

static void
test_misc(void)
{
	const nvrm_backend_ops *o = &nvrm_backend_rm_ops;
	nvrm_backend *be;
	nvrm_gpu *g;
	uint64_t v;
	char err[200], buf[64];
	uint32_t id;
	unsigned n;

	reset_kernel();
	/* a property the backend does not know */
	CHECK_EQ(o->open(&be, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(o->list_gpus(be, &id, 1, &n, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(o->gpu_open(be, id, &g, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(o->gpu_u64(g, NVRM_P_COUNT, 0, &v), NVRM_R_BACKEND_NONE);
	CHECK_EQ(o->gpu_str(g, NVRM_SP_COUNT, buf, sizeof(buf)),
	    NVRM_R_BACKEND_NONE);
	o->gpu_close(g);
	o->close(be);
	CHECK_EQ(K.nlive, 0);
	/* the caller's room limits the class list, and nothing is written
	 * past that room */
	reset_kernel();
	{
		uint32_t cl[3];

		cl[0] = cl[1] = cl[2] = 0xffffffffu;
		CHECK_EQ(o->open(&be, err, sizeof(err)), NVRM_OK);
		CHECK_EQ(o->list_gpus(be, &id, 1, &n, err, sizeof(err)), NVRM_OK);
		CHECK_EQ(o->gpu_open(be, id, &g, err, sizeof(err)), NVRM_OK);
		CHECK_EQ(o->gpu_classes(g, cl, 2, &n), 0);
		CHECK_EQ(n, 2);
		CHECK_EQ(cl[2], 0xffffffffu);
		o->gpu_close(g);
		o->close(be);
	}
	/* the probe follows the control device */
	CHECK_EQ(o->probe(), 1);
	/* NULL restores the real system calls */
	nvrm_rm_set_sys(NULL);
	CHECK_EQ(o->probe(), access("/dev/nvidiactl", F_OK) == 0);
	nvrm_rm_set_sys(&scripted);
}

/* The running version takes the driver version's reason through the one
 * id helper: every reason id survives, an unknown or missing one is reported
 * as os_not_reported. */
static void
test_running_reason_ids(void)
{
	nvrm_backend be;
	int r;

	memset(&be, 0, sizeof(be));
	for (r = 1; r < NVRM_R__COUNT; r++) {
		be.driver.reason = nvrm_reason_id(r);
		nvrm_rm_sync_running_version(&be);
		CHECK_EQ(be.running.reason, r);
	}
	be.driver.reason = "not_a_reason";
	nvrm_rm_sync_running_version(&be);
	CHECK_EQ(be.running.reason, NVRM_R_OS_NOT_REPORTED);
	be.driver.reason = NULL;
	nvrm_rm_sync_running_version(&be);
	CHECK_EQ(be.running.reason, NVRM_R_OS_NOT_REPORTED);
	be.driver.available = 1;
	be.driver.reason = nvrm_reason_id(NVRM_R_OS_CALL_FAILED);
	nvrm_rm_sync_running_version(&be);
	CHECK_EQ(be.running.reason, NVRM_R_NONE);
}
