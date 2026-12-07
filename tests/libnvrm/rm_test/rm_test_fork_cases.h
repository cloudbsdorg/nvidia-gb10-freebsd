/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_test_fork_cases.h - 5 test cases: fork_close, version_closes_fd, open_failures, ... of rm_test.  Included by rm_test.c, in order; not a file of its own.
 */

/* A forked child shares the open file, and so the RM client.  Its nvrm_close
 * must free nothing in the RM: the parent's client stays live.  The child
 * checks its own view of the scripted kernel and reports by exit status.
 * With reuse_pid the child is also told it has the parent's process id (a
 * grandchild given the id of an exited parent): the fork generation, not the
 * id, must keep it from freeing. */
static void
fork_close_child(int reuse_pid)
{
	nvrm_ctx *ctx;
	char err[300];
	int rc, st, live, freed;
	pid_t pid;

	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	live = K.nlive;
	freed = K.nfree;
	CHECK(live > 0);
	parent_pid = getpid();
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		if (reuse_pid)
			nvrm_getpid_hook = parent_pid_hook;
		nvrm_close(ctx);
		if (K.nfree != freed || K.nlive != live || K.bad != 0)
			printf("FAIL fork: the child's close freed RM objects "
			    "(free %d -> %d, live %d -> %d)\n", freed, K.nfree,
			    live, K.nlive);
		exit(K.nfree == freed && K.nlive == live && K.bad == 0 ?
		    0 : 1);
	}
	CHECK(pid > 0);
	CHECK(waitpid(pid, &st, 0) == pid);
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
	/* the parent closes its own client normally (the child checked, in its
	 * own copy of the scripted kernel, that it freed nothing) */
	nvrm_close(ctx);
	CHECK_EQ(K.nlive, 0);
	CHECK_EQ(K.bad, 0);
}

static void
test_fork_close(void)
{
	fork_close_child(0);
	fork_close_child(1);
}

/* A version mismatch closes the control descriptor it opened, and the scripted
 * kernel's own count is not fooled by a failed open or a double close. */
static void
test_version_closes_fd(void)
{
	nvrm_ctx *ctx;
	char err[300];
	int rc;

	reset_kernel();
	K.reply_unrecognized = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_VERSION);
	CHECK(ctx == NULL);
	CHECK_EQ(K.nfd, 0);
	CHECK_EQ(K.bad, 0);
	/* the counter counts results: -1 is closed with no effect and no leak */
	CHECK_EQ(scripted.close(-1), -1);
	CHECK_EQ(K.nfd, 0);
	CHECK_EQ(K.bad, 0);
	/* a descriptor closed twice is a bad call, not a negative leak */
	reset_kernel();
	rc = scripted.open("/dev/nvidiactl", O_RDWR);
	CHECK(rc >= 0);
	CHECK_EQ(K.nfd, 1);
	CHECK_EQ(scripted.close(rc), 0);
	CHECK_EQ(scripted.close(rc), -1);
	CHECK_EQ(K.nfd, 0);
	CHECK_EQ(K.bad, 0);
	/* a failed open is not a descriptor */
	reset_kernel();
	K.fail_open = 1;
	CHECK_EQ(scripted.open("/dev/nvidiactl", O_RDWR), -1);
	CHECK_EQ(K.nfd, 0);
	/* a close that really closes something not counted as open is reported */
	reset_kernel();
	rc = open("/dev/null", O_RDWR);
	CHECK_EQ(scripted.close(rc), 0);
	CHECK_EQ(K.nfd, -1);
	CHECK_EQ(K.bad, 1);
	reset_kernel();
}

static void
test_open_failures(void)
{

	nvrm_ctx *ctx;
	char err[300];
	int rc;

	reset_kernel();
	K.fail_open = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_OPEN);
	CHECK(ctx == NULL && strstr(err, "/dev/nvidiactl") != NULL);

	/* a kernel module of another RM version: refused, and says which */
	reset_kernel();
	K.version = "580.99.01";
	K.banner = "NVIDIA UNIX Open Kernel Module for aarch64  580.99.01";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_VERSION);
	CHECK(strstr(err, "580.99.01") != NULL);
	CHECK(strstr(err, "built for RM " NVRM_RM_VERSION) != NULL);
	CHECK(strstr(err, "refuses to run") != NULL);
	CHECK_EQ(K.nalloc, 0);			/* nothing past the check */
	/* control: the same module version is accepted */
	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	nvrm_close(ctx);
	/* the module cannot be asked for its version: the message says so */
	reset_kernel();
	K.version = "other";
	K.fn_ver = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_VERSION);
	CHECK(strstr(err, "unknown (hw.nvidia.version") != NULL);
	CHECK(strstr(err, "\"no version\"") == NULL);
	CHECK(strstr(err, "install the " NVRM_RM_VERSION) != NULL);

	/* the version ioctl itself fails: an I/O error, not a mismatch */
	reset_kernel();
	K.fail_ioctl_nr = NV_ESC_CHECK_VERSION_STR;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "version check") != NULL);
	CHECK(strstr(err, "does not match") == NULL);
	CHECK_EQ(K.nalloc, 0);

	/* the ioctl succeeds but the module does not recognise the request */
	reset_kernel();
	K.reply_unrecognized = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_VERSION);
	CHECK_EQ(K.nalloc, 0);

	/* the RM client cannot be allocated */
	reset_kernel();
	K.fail_alloc_class = NV01_ROOT;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "RM client") != NULL);
}

static void
test_list_failures(void)
{
	nvrm_ctx *ctx;
	char err[300];
	int rc;

	reset_kernel();
	K.fail_ioctl_nr = NV_ESC_IOCTL_XFER_CMD;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "NV_ESC_CARD_INFO") != NULL);
	CHECK_EQ(K.nlive, 0);

	/* the OS layer has no GPU: a success with zero devices, and the
	 * client is still freed at close */
	reset_kernel();
	K.ngpus = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	CHECK(ctx != NULL);
	CHECK_EQ(nvrm_device_count(ctx), 0);
	CHECK_EQ(K.nlive, 1);			/* the client */
	nvrm_close(ctx);
	CHECK_EQ(K.nlive, 0);

	reset_kernel();
	K.fail_ioctl_nr = NV_ESC_ATTACH_GPUS_TO_FD;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "ATTACH_GPUS_TO_FD") != NULL);

	reset_kernel();
	K.fail_probed = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "GET_PROBED_IDS") != NULL);

	reset_kernel();
	K.fail_ctl_cmd = NV0000_CTRL_CMD_GPU_ATTACH_IDS;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "ATTACH_IDS") != NULL);
	CHECK_EQ(K.nlive, 0);
}

static void
test_gpu_failures(void)
{
	nvrm_ctx *ctx;
	char err[300];
	int rc;

	reset_kernel();
	K.fail_ctl_cmd = NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "GET_ID_INFO_V2") != NULL);
	CHECK_EQ(K.nlive, 0);

	reset_kernel();
	K.fail_alloc_class = NV01_DEVICE_0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "NV01_DEVICE_0") != NULL);
	CHECK_EQ(K.nlive, 0);

	/* a failed subdevice frees the device it hung from */
	reset_kernel();
	K.fail_alloc_class = NV20_SUBDEVICE_0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(err, "NV20_SUBDEVICE_0") != NULL);
	CHECK_EQ(K.nlive, 0);
	CHECK_EQ(K.bad, 0);
}
