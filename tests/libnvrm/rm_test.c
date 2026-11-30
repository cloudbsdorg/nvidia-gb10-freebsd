/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_test.c - tests of the RM backend against a scripted kernel: a stand-in
 * for /dev/nvidiactl that implements the RM escapes with NVIDIA's own
 * structures, checks every request (ioctl number, object handle and class,
 * parameter size, field values) and answers from a table shaped like the
 * RTX 5060 Ti (values as read from pciconf).  It proves the
 * marshalling and the call order without a driver; the live proof is
 * nvrm-info on the real driver.  Every error path of the backend is driven by making
 * the scripted kernel fail that one step.
 */
#include <sys/param.h>
#include <sys/ioctl.h>
#include <sys/filio.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvtypes.h>
#include <nvstatus.h>
#include <nvmisc.h>
#include <nvos.h>
#include <nv-ioctl.h>
#include <nv_escape.h>
#include <class/cl0000.h>
#include <class/cl0080.h>
#include <class/cl2080.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl0080/ctrl0080gpu.h>
#include <ctrl/ctrl2080/ctrl2080bios.h>
#include <ctrl/ctrl2080/ctrl2080bus.h>
#include <ctrl/ctrl2080/ctrl2080fb.h>
#include <ctrl/ctrl2080/ctrl2080gpu.h>
#include <ctrl/ctrl2080/ctrl2080gr.h>
#include <ctrl/ctrl2080/ctrl2080gsp.h>
#include <ctrl/ctrl2080/ctrl2080mc.h>

#include "nvrm_internal.h"
#include "nvrm_rm_priv.h"
#include "nvrm_rm_sys.h"
#include "t.h"
#include "t_version.h"

#include "fault_calloc.h"

#include "scripted_rm.h"

static nvrm_ctx *
enum_rm(int *rc, char *err, size_t errlen)
{
	nvrm_enum_opts o = { "rm" };
	nvrm_ctx *ctx;

	*rc = nvrm_enumerate(&ctx, &o, err, errlen);
	return (ctx);
}

static const nvrm_device_info *
info0(nvrm_ctx *ctx)
{
	if (ctx == NULL) {
		printf("fatal: enumerate failed\n");
		exit(1);
	}
	return (nvrm_device_info_get(nvrm_device_get(ctx, 0)));
}

/* ---- tests -------------------------------------------------------------- */

/* One more sysctl of the table. */
static void
set_sys(int slot, const char *key, const char *val, int err)
{
	K.in.sys[slot].key = key;
	K.in.sys[slot].val = val;
	K.in.sys[slot].err = err;
}

/* The PCI function: one test per way the location can be missing or wrong. */
static void
check_function(const char *what, int want_reason, uint64_t want_value)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	typeof(K.in) in = K.in;
	char err[300];
	int rc;

	/* a fresh kernel for each run, with the inputs the caller set */
	reset_kernel();
	K.in = in;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	i = info0(ctx);
	if (i->pci_function.reason != want_reason ||
	    (want_reason == NVRM_R_NONE && i->pci_function.value != want_value))
		printf("  pci_function (%s): reason %d (want %d) value %ju\n",
		    what, i->pci_function.reason, want_reason,
		    (uintmax_t)i->pci_function.value);
	CHECK_EQ(i->pci_function.reason, want_reason);
	if (want_reason == NVRM_R_NONE)
		CHECK_EQ(i->pci_function.value, want_value);
	/* nothing else about the device depends on it */
	CHECK(NVRM_HAVE(i->pci_bus));
	CHECK(NVRM_HAVE(i->uuid));
	if (K.bad)
		printf("  kernel refused: %s\n", K.badmsg);
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

/* Where the location is: nvidia attaches under vgapci and its own %location
 * is empty (the strings of the GB10 host this was found on). */
static void
test_pci_function_parent(void)
{
	/* the real host: unit 1, empty location, parent vgapci1; two other
	 * vgapci units (an AMD card, an ASPEED one) are no GPU of ours */
	reset_kernel();
	K.in.card_domain = 13;
	K.in.card_bus = 1;
	K.in.unit_loc[1] = "";
	K.in.unit_loc[2] = NULL;
	set_sys(0, "dev.nvidia.1.%parent", "vgapci1", 0);
	set_sys(1, "dev.vgapci.1.%location",
	    "slot=0 function=0 dbsf=pci13:1:0:0", 0);
	set_sys(2, "dev.vgapci.0.%location",
	    "slot=0 function=0 dbsf=pci12:3:0:0", 0);
	set_sys(3, "dev.vgapci.2.%location",
	    "slot=0 function=0 dbsf=pci4:2:0:0", 0);
	check_function("the real host", NVRM_R_NONE, 0);
	/* the unit's own location wins over its parent's */
	K.in.unit_loc[1] = "slot=0 function=2 dbsf=pci13:1:0:2";
	check_function("own location first", NVRM_R_NONE, 2);

	/* only a read that returned text counts as a location read */
	reset_kernel();
	K.in.unit_loc[2] = NULL;
	K.in.sys[0].key = NULL;
	K.in.sys[1].key = NULL;
	check_function("nothing to read", NVRM_R_OS_NOT_REPORTED, 0);
	CHECK_EQ(K.saw_unit_loc, 0);
	/* an empty location and no parent to ask: not reported */
	reset_kernel();
	K.in.sys[0].key = NULL;
	check_function("no %parent", NVRM_R_OS_NOT_REPORTED, 0);
	set_sys(0, "dev.nvidia.2.%parent", "", 0);
	check_function("empty %parent", NVRM_R_OS_NOT_REPORTED, 0);

	/* a parent that cannot be read, or has no location to give */
	reset_kernel();
	set_sys(0, "dev.nvidia.2.%parent", "vgapci1", 0);
	set_sys(1, "dev.vgapci.1.%location", NULL, EIO);
	check_function("parent location read fails", NVRM_R_VALUE_UNUSABLE, 0);
	set_sys(1, "dev.vgapci.1.%location", "slot=0 function=3", 0);
	check_function("parent location has no dbsf", NVRM_R_VALUE_UNUSABLE, 0);
	set_sys(1, NULL, NULL, 0);		/* no dev.vgapci.1 at all */
	check_function("parent does not exist", NVRM_R_VALUE_UNUSABLE, 0);
	set_sys(1, "dev.vgapci.1.%location", "", 0);
	check_function("parent location empty, no grandparent",
	    NVRM_R_VALUE_UNUSABLE, 0);
	set_sys(0, "dev.nvidia.2.%parent", NULL, EIO);
	check_function("%parent read fails", NVRM_R_VALUE_UNUSABLE, 0);
	set_sys(0, "dev.nvidia.2.%parent", "vgapci", 0);	/* no unit number */
	check_function("parent without a unit number", NVRM_R_VALUE_UNUSABLE, 0);
	set_sys(0, "dev.nvidia.2.%parent", "vgapci-", 0);	/* ends in a symbol */
	check_function("parent ends in a symbol", NVRM_R_VALUE_UNUSABLE, 0);
	set_sys(0, "dev.nvidia.2.%parent", "7", 0);		/* no name */
	check_function("parent without a name", NVRM_R_VALUE_UNUSABLE, 0);
	set_sys(0, "dev.nvidia.2.%parent",
	    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1", 0);
	/* 65 characters: it is read whole (the buffer holds NVRM_STR_MAX) and
	 * only split_devname's size check refuses it (its node holds 48) */
	check_function("parent name too long", NVRM_R_VALUE_UNUSABLE, 0);

	/* one parent is the cap: a location two parents up is not looked for */
	reset_kernel();
	set_sys(0, "dev.nvidia.2.%parent", "bus1", 0);
	set_sys(1, "dev.bus.1.%location", "", 0);
	set_sys(2, "dev.bus.1.%parent", "bus2", 0);
	set_sys(3, "dev.bus.2.%location", "slot=0 dbsf=pci0:13:0:6", 0);
	check_function("location two parents up", NVRM_R_VALUE_UNUSABLE, 0);
	/* an empty location and an empty %parent one parent up */
	set_sys(2, "dev.bus.1.%parent", "", 0);
	check_function("empty %parent of the parent", NVRM_R_VALUE_UNUSABLE, 0);
	/* a parent named as a path of nodes is not a device name */
	reset_kernel();
	set_sys(0, "dev.nvidia.2.%parent", "a.b1", 0);
	check_function("parent named as a path", NVRM_R_VALUE_UNUSABLE, 0);

	/* a unit with no location and no parent may be the card: a lone match
	 * beside it is not trusted, no match is "not reported" */
	reset_kernel();
	K.in.unit_loc[2] = "";
	K.in.sys[0].key = NULL;
	K.in.unit_loc[4] = "slot=0 function=5 dbsf=pci0:13:0:5";
	check_function("a unit with no location beside a match",
	    NVRM_R_VALUE_UNUSABLE, 0);
}

static void
test_pci_function(void)
{
	/* source unavailable: no dev.nvidia unit has a location at all */
	reset_kernel();
	K.in.unit_loc[2] = NULL;
	check_function("no unit", NVRM_R_OS_NOT_REPORTED, 0);

	/* unit mismatch: each of domain, bus and slot differs in turn, and the
	 * unit that matches is not the first nor the last unit */
	reset_kernel();
	K.in.unit_loc[0] = "slot=0 function=1 dbsf=pci1:13:0:1";
	K.in.unit_loc[1] = "slot=0 function=1 dbsf=pci0:14:0:1";
	K.in.unit_loc[2] = "slot=1 function=1 dbsf=pci0:13:1:1";
	check_function("only other devices", NVRM_R_OS_NOT_REPORTED, 0);
	K.in.unit_loc[3] = "slot=0 function=5 dbsf=pci0:13:0:5";
	check_function("the match among others", NVRM_R_NONE, 5);

	/* more than one unit at the slot: two functions of one device */
	reset_kernel();
	K.in.unit_loc[4] = "slot=0 function=1 dbsf=pci0:13:0:1";
	check_function("two units at the slot", NVRM_R_VALUE_UNUSABLE, 0);

	/* a unit whose location cannot be parsed might have been the card */
	reset_kernel();
	K.in.unit_loc[2] = "slot=0 function=3";			/* no dbsf */
	check_function("no dbsf", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[5] = "dbsf=pci0:13:0:oops";
	check_function("two malformed units", NVRM_R_VALUE_UNUSABLE, 0);
	reset_kernel();
	K.in.unit_loc[5] = "dbsf=pci0:13:0:oops";
	check_function("malformed unit, one match", NVRM_R_VALUE_UNUSABLE, 0);

	/* a location read that fails for any reason but "no such unit": the
	 * card's own unit, then another unit beside a good match */
	reset_kernel();
	K.in.unit_loc[2] = NULL;
	K.in.unit_err[2] = EIO;
	check_function("card unit read fails (EIO)", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_err[2] = ENOMEM;			/* a location longer than the buffer */
	check_function("card unit read fails (ENOMEM)", NVRM_R_VALUE_UNUSABLE, 0);
	reset_kernel();
	K.in.unit_err[4] = EPERM;
	check_function("other unit read fails beside a match", NVRM_R_VALUE_UNUSABLE, 0);
	reset_kernel();
	K.in.unit_err[4] = ENOENT;			/* ENOENT is an absent unit */
	check_function("ENOENT is no unit", NVRM_R_NONE, 3);

	/* the key is a whole word */
	reset_kernel();
	K.in.unit_loc[2] = "xdbsf=pci0:13:0:3";
	check_function("key inside a longer word", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[2] = "slot=0 dbsf=pci0:13:0:3";
	check_function("key after a space", NVRM_R_NONE, 3);

	/* the malformed shapes: each is rejected, none is read as a number */
	reset_kernel();
	K.in.unit_loc[2] = NULL;
	K.in.unit_loc[0] = "dbsf=pci:13:0:3";			/* empty domain */
	check_function("empty field", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[0] = "dbsf=pci0:13:0";			/* three fields */
	check_function("three fields", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[0] = "dbsf=pci0.13.0.3";			/* wrong separator */
	check_function("separator", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[0] = "dbsf=pci0:13:0:3x";			/* trailing junk */
	check_function("trailing junk", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[0] = "dbsf=pci0:13:0:99999999999";		/* over 32 bits */
	check_function("too large", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[0] = "dbsf=pci0:13:0:99999999999999999999999999";	/* ERANGE */
	check_function("out of range", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[0] = "dbsf=pci0:-13:0:3";			/* a sign */
	check_function("signed", NVRM_R_VALUE_UNUSABLE, 0);
	K.in.unit_loc[0] = "dbsf=pci0:13:0:3 pnpinfo=x";		/* more after a space */
	check_function("space after", NVRM_R_NONE, 3);
	K.in.unit_loc[0] = "dbsf=pci0:13:0:";			/* nothing after : */
	check_function("empty last field", NVRM_R_VALUE_UNUSABLE, 0);
}

static void
test_happy(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	char err[300];
	int rc;

	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	if (rc != NVRM_OK)
		printf("  enumerate: %s (kernel: %s)\n", err, K.badmsg);
	CHECK(ctx != NULL);
	CHECK_EQ(K.bad, 0);
	if (K.bad)
		printf("  kernel refused: %s\n", K.badmsg);
	CHECK(K.saw_version && K.saw_card && K.saw_attach_fd && K.saw_client);
	CHECK_EQ(K.cmds_seen[0], 1);		/* ATTACH_IDS once */
	i = info0(ctx);
	t_check_common_device(i);
	CHECK_EQ(i->pci_bus.value, 13);
	/* the function comes from the unit at the card's location (unit 2,
	 * function 3 in the scripted kernel), live: not assumed 0 */
	CHECK(NVRM_HAVE(i->pci_function));
	CHECK_EQ(i->pci_function.value, 3);
	CHECK_EQ(i->pci_function.source, NVRM_S_OS);
	CHECK(K.saw_unit_loc > 0);
	CHECK_EQ(i->pci_revision.value, 0xa1);
	CHECK_EQ(i->rm_gpu_id.value, 0x0d00);
	CHECK_STR(i->uuid.value, "GPU-11111111-2222-4333-8444-555555555555");
	CHECK_EQ(i->sm_version_major.value, 12);
	CHECK_EQ(i->sm_version_minor.value, 0);
	CHECK_EQ(i->bar1_size.value, 8ULL << 30);
	CHECK_EQ(i->max_page_size.value, 512ULL << 20);
	CHECK_EQ(i->numa_node.reason, NVRM_R_NO_NUMA);
	CHECK_EQ(i->classes.count, 3);
	CHECK(i->caps[0].value == 1 && NVRM_HAVE(i->caps[0]));
	CHECK(i->caps[1].value == 0 && NVRM_HAVE(i->caps[1]));
	CHECK(i->caps[3].value == 1);
	CHECK(NVRM_HAVE(i->caps[4]) && i->caps[4].value == 0);	/* soc */
	CHECK(NVRM_HAVE(i->caps[5]) && i->caps[5].value == 0);
	CHECK(NVRM_HAVE(i->caps[6]) && i->caps[6].value == 1);
	CHECK(i->caps[6].source == NVRM_S_OS);
	CHECK(strstr(nvrm_rm_running_version(ctx)->value, NVRM_RM_VERSION));
	/* refresh queries again; every object is freed at close */
	CHECK_EQ(nvrm_device_refresh(nvrm_device_get(ctx, 0)), NVRM_OK);
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
	CHECK_EQ(K.nlive, 0);			/* nothing leaked in the RM */
	CHECK_EQ(K.nfd, 0);			/* and no descriptor */
	CHECK_EQ(K.nalloc, K.nfree);
	CHECK_EQ(K.bad, 0);

	/* a unified-memory part: NUMA node, SoC and coherent memory flags */
	reset_kernel();
	K.numa = 3;
	K.soc = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	i = info0(ctx);
	CHECK(NVRM_HAVE(i->numa_node));
	CHECK_EQ(i->numa_node.value, 3);
	CHECK(i->caps[4].value == 1 && i->caps[5].value == 1);
	nvrm_close(ctx);

	/* two GPUs; one has no card record (the OS layer lost it) */
	reset_kernel();
	K.ngpus = 2;
	K.have_card[1] = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	CHECK_EQ(nvrm_device_count(ctx), 2);
	CHECK(!NVRM_HAVE(nvrm_device_info_get(nvrm_device_get(ctx, 1))->pci_bus));
	CHECK_EQ(nvrm_device_info_get(nvrm_device_get(ctx, 1))->pci_bus.reason,
	    NVRM_R_OS_NOT_REPORTED);
	CHECK(NVRM_HAVE(nvrm_device_info_get(nvrm_device_get(ctx, 0))->pci_bus));
	/* with no card record there is nothing to check the PCI id layout
	 * against, so the subsystem ids are withheld too */
	CHECK(!NVRM_HAVE(nvrm_device_info_get(nvrm_device_get(ctx, 1))->pci_subsystem_vendor));
	CHECK(NVRM_HAVE(nvrm_device_info_get(nvrm_device_get(ctx, 0))->pci_subsystem_vendor));
	nvrm_close(ctx);
	CHECK_EQ(K.nlive, 0);
	CHECK_EQ(K.bad, 0);
}

static void
test_device_versions(void)
{
	static const uint32_t vbios[] = { 0x96, 0x06, 0x1e, 0x00, 0x4a };
	static const uint32_t gsp[] = { 580, 178, 4 };
	nvrm_ctx *ctx;
	char err[300];
	int rc;

	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_version_field(info0(ctx), "vbios", "96.06.1e.00.4a", vbios, 5);
	t_check_version_field(info0(ctx), "gsp_firmware", "580.178.04", gsp, 3);
	CHECK_EQ(K.saw_vbios_revision, 1);
	CHECK_EQ(K.saw_vbios_oem_revision, 1);
	CHECK_EQ(K.saw_gsp, 1);
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);

	/* Each control failure is an RM failure on only its own value. */
	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_BIOS_GET_INFO_V2;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version_field(info0(ctx), "vbios", "", "rm_control_failed");
	t_check_version_field(info0(ctx), "gsp_firmware", "580.178.04", gsp, 3);
	nvrm_close(ctx);

	/* The second BIOS request can fail after the revision succeeded. */
	reset_kernel();
	K.fail_vbios_oem = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version_field(info0(ctx), "vbios", "", "rm_control_failed");
	t_check_version_field(info0(ctx), "gsp_firmware", "580.178.04", gsp, 3);
	CHECK_EQ(K.saw_vbios_revision, 1);
	CHECK_EQ(K.saw_vbios_oem_revision, 1);
	nvrm_close(ctx);

	reset_kernel();
	K.fail_ctl_cmd = NV2080_CTRL_CMD_GSP_GET_FEATURES;
	K.fail_ctl_status = NV_ERR_GENERIC;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_version_field(info0(ctx), "vbios", "96.06.1e.00.4a", vbios, 5);
	t_check_unavailable_version_field(info0(ctx), "gsp_firmware", "", "rm_control_failed");
	nvrm_close(ctx);

	/* bValid is authoritative; its firmware buffer is meaningless without it. */
	reset_kernel();
	K.gsp_valid = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version_field(info0(ctx), "gsp_firmware", "", "rm_not_supported");
	nvrm_close(ctx);

	reset_kernel();
	K.gsp_firmware = "";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version_field(info0(ctx), "gsp_firmware", "", "version_unparsed");
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

static void
check_sysctl_mismatch(const char *string, int major, int minor, int patch,
    const char *suffix)
{
	nvrm_ctx *ctx;
	char err[300];
	int rc;

	reset_kernel();
	K.version_parts = 1;
	K.version_string = string;
	K.version_major = major;
	K.version_minor = minor;
	K.version_patch = patch;
	K.version_suffix = suffix;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_driver_version(ctx), string,
	    "version_inconsistent");
	CHECK_STR(nvrm_reason_id(nvrm_rm_running_version(ctx)->reason),
	    "version_inconsistent");
	CHECK_STR(nvrm_rm_running_version(ctx)->value, string);
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

static void test_banner_lengths(void);
static void test_rm_api_versions(void);

static void
test_versions(void)
{
	nvrm_ctx *ctx;
	char err[300], small[8];
	size_t len;
	int rc;

	/* The real banner is longer than nvrm_str.  The old short-string sysctl
	 * read fails with ENOMEM; the bounded fallback still finds its version. */
	reset_kernel();
	len = sizeof(small);
	errno = 0;
	CHECK_EQ(k_sysctl("hw.nvidia.version", small, &len), -1);
	CHECK_EQ(errno, ENOMEM);
	CHECK(len > sizeof(small));
	len = 0;
	CHECK_EQ(k_sysctl("hw.nvidia.version", NULL, &len), 0);
	CHECK_EQ(len, strlen(K.banner) + 1);
	K.saw_version_probe = 0;
	K.banner_reads = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	CHECK_EQ(K.saw_version_query, 1);
	CHECK_EQ(K.saw_version_probe, 1);
	CHECK_EQ(K.banner_reads, 1);
	CHECK_STR(nvrm_rm_running_version(ctx)->value, "580.178.04");
	CHECK(strstr(nvrm_rm_running_version(ctx)->value, "NVIDIA") == NULL);
	t_check_version3(nvrm_driver_version(ctx), "580.178.04", 580, 178, 4, "");
	t_check_version3(nvrm_rm_api_version(ctx), "580.178.04", 580, 178, 4, "");
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);

	/* Matching integer sysctls corroborate the parsed source string. */
	reset_kernel();
	K.version_parts = 1;
	K.version_string = "580.178.04-rc1";
	K.version_suffix = "-rc1";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_version3(nvrm_driver_version(ctx), "580.178.04-rc1", 580, 178, 4,
	    "-rc1");
	CHECK_STR(nvrm_rm_running_version(ctx)->value, "580.178.04-rc1");
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);

	/* An absent numeric part reads 0; the original two-part string remains. */
	reset_kernel();
	K.version_parts = 1;
	K.version_string = "580.178";
	K.version_patch = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	{
		const uint32_t parts[] = { 580, 178 };

		t_check_version(nvrm_driver_version(ctx), "580.178", parts, 2, "");
	}
	CHECK_STR(nvrm_rm_running_version(ctx)->value, "580.178");
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);

	/* Integer or suffix disagreement has its own consistency reason. */
	check_sysctl_mismatch("580.178.04", 579, 178, 4, "");
	check_sysctl_mismatch("580.178.04", 580, 177, 4, "");
	check_sysctl_mismatch("580.178.04", 580, 178, 3, "");
	check_sysctl_mismatch("580.178.04-rc1", 580, 178, 4, "-other");

	reset_kernel();
	K.version_parts = 1;
	K.version_available = 0;
	K.version_string = "N/A";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_driver_version(ctx), "N/A",
	    "version_unparsed");
	CHECK_EQ(nvrm_rm_running_version(ctx)->reason, NVRM_R_VERSION_UNPARSED);
	CHECK_STR(nvrm_rm_running_version(ctx)->value, "N/A");
	nvrm_close(ctx);

	/* An available flag cannot make an unreadable source string numeric. */
	reset_kernel();
	K.version_parts = 1;
	K.version_string = "N/A";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_driver_version(ctx), "N/A",
	    "version_unparsed");
	CHECK_EQ(nvrm_rm_running_version(ctx)->reason, NVRM_R_VERSION_UNPARSED);
	CHECK_STR(nvrm_rm_running_version(ctx)->value, "N/A");
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);

	reset_kernel();
	K.banner = "NVIDIA UNIX Open Kernel Module without a version";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_driver_version(ctx), "",
	    "version_unparsed");
	nvrm_close(ctx);

	reset_kernel();
	K.fn_ver = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_driver_version(ctx), "",
	    "os_not_reported");
	nvrm_close(ctx);

	test_banner_lengths();
	test_rm_api_versions();
}

static void
test_banner_lengths(void)
{
	nvrm_ctx *ctx;
	char err[300], banner[601];
	static char too_long[64 * 1024 + 1];
	int rc;

	/* A real 600-byte banner needs a length probe and more than 512 bytes. */
	reset_kernel();
	memset(banner, 'x', sizeof(banner) - 1);
	banner[sizeof(banner) - 1] = '\0';
	memcpy(banner, "NVIDIA ", sizeof("NVIDIA ") - 1);
	memcpy(banner + 580, " 580.178.04 ", sizeof(" 580.178.04 ") - 1);
	K.banner = banner;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_version3(nvrm_driver_version(ctx), "580.178.04", 580, 178, 4,
	    "");
	CHECK_EQ(K.saw_version_probe, 1);
	CHECK_EQ(K.banner_reads, 1);
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);

	/* A failure after a successful probe is still an unavailable OS value. */
	reset_kernel();
	K.fail_banner_read = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_driver_version(ctx), "",
	    "os_not_reported");
	CHECK_EQ(K.saw_version_probe, 1);
	CHECK_EQ(K.banner_reads, 1);
	nvrm_close(ctx);

	/* Beyond 64 KiB: do not read; call it unparsed, not OS absence. */
	reset_kernel();
	memset(too_long, 'x', sizeof(too_long) - 1);
	too_long[sizeof(too_long) - 1] = '\0';
	K.banner = too_long;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_driver_version(ctx), "",
	    "version_unparsed");
	CHECK_EQ(K.saw_version_probe, 1);
	CHECK_EQ(K.banner_reads, 0);
	nvrm_close(ctx);

	/* A successful but empty probe is malformed, not an empty allocation. */
	reset_kernel();
	K.banner_probe_zero = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_driver_version(ctx), "",
	    "version_unparsed");
	CHECK_EQ(K.saw_version_probe, 1);
	CHECK_EQ(K.banner_reads, 0);
	nvrm_close(ctx);
}

static void
test_rm_api_versions(void)
{
	nvrm_ctx *ctx;
	char err[300];
	int rc;

	reset_kernel();
	K.rm_api_version = "580.178.04+rm-query";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_version3(nvrm_rm_api_version(ctx), "580.178.04+rm-query", 580, 178,
	    4, "+rm-query");
	nvrm_close(ctx);

	reset_kernel();
	K.rm_api_version = "??";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_rm_api_version(ctx), "??",
	    "version_unparsed");
	nvrm_close(ctx);

	reset_kernel();
	K.query_unrecognized = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_rm_api_version(ctx), "", "rm_not_supported");
	nvrm_close(ctx);

	reset_kernel();
	K.fail_version_query = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	t_check_unavailable_version(nvrm_rm_api_version(ctx), "", "os_call_failed");
	CHECK_EQ(K.saw_version_query, 1);
	CHECK_EQ(K.bad, 0);
	nvrm_close(ctx);
}

static pid_t parent_pid;

static pid_t
parent_pid_hook(void)
{
	return (parent_pid);
}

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
	CHECK(!NVRM_HAVE(info0(ctx)->family));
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

/* The engine information, the names and the video memory: what the RM
 * answers for them. */
static void
test_engine_info(void)
{
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	char err[300];
	int rc;

	reset_kernel();
	ctx = enum_rm(&rc, err, sizeof(err));
	i = info0(ctx);
	/* the marketing name of the GPU */
	CHECK_STR(i->device_name.value, "NVIDIA Test Graphics Adapter");
	CHECK(i->device_name.source == NVRM_S_RM);
	/* the engine limits */
	CHECK_EQ(i->max_warps_per_mp.value, 48);
	CHECK_EQ(i->mp_per_tpc.value, 2);
	/* the zcull information */
	CHECK_EQ(i->zcull_width_align_pixels.value, 64);
	CHECK_EQ(i->zcull_height_align_pixels.value, 32);
	CHECK_EQ(i->zcull_aliquot_total.value, 1024);
	CHECK_EQ(i->zcull_region_multiplier.value, 64);
	CHECK_EQ(i->zcull_region_header_bytes.value, 32);
	CHECK_EQ(i->zcull_subregion_header_bytes.value, 16);
	/* the cache line the OS layer reports */
	CHECK_EQ(i->nc_flush_granularity.value, 64);
	CHECK(i->nc_flush_granularity.source == NVRM_S_OS);
	/* the video memory */
	CHECK_EQ(i->vram_free.value, 12ULL << 30);
	CHECK_EQ(i->vram_used.value, 4ULL << 30);
	CHECK(i->vram_used.source == NVRM_S_DERIVED);
	nvrm_close(ctx);

	/* a cache line of zero: the page size is the safe answer */
	reset_kernel();
	K.fn_cache_line = 0;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(info0(ctx)->nc_flush_granularity.value,
	    (uint64_t)getpagesize());
	nvrm_close(ctx);

	/* no cache line at all: the page size is the safe answer */
	reset_kernel();
	K.fn_cache_line = -1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(info0(ctx)->nc_flush_granularity.value,
	    (uint64_t)getpagesize());
	nvrm_close(ctx);

	/* the name control fails */
	reset_kernel();
	K.fail_name = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->device_name));
	CHECK_EQ(info0(ctx)->device_name.reason, NVRM_R_RM_UNSUPPORTED);
	nvrm_close(ctx);

	/* an empty name is not a name */
	reset_kernel();
	K.device_name = "";
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->device_name));
	CHECK_EQ(info0(ctx)->device_name.reason, NVRM_R_RM_FAILED);
	nvrm_close(ctx);

	/* the zcull control fails */
	reset_kernel();
	K.fail_zcull = 1;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK(!NVRM_HAVE(info0(ctx)->zcull_width_align_pixels));
	CHECK_EQ(info0(ctx)->zcull_width_align_pixels.reason,
	    NVRM_R_RM_UNSUPPORTED);
	CHECK(!NVRM_HAVE(info0(ctx)->zcull_subregion_header_bytes));
	nvrm_close(ctx);
}

int
main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	nvrm_rm_set_sys(&scripted);
	test_happy();
	test_pci_function();
	test_pci_function_parent();
	test_device_versions();
	test_versions();
	test_fork_close();
	test_version_closes_fd();
	test_open_failures();
	test_list_failures();
	test_gpu_failures();
	test_property_failures();
	test_alloc_and_real_calls();
	test_least_privilege();
	test_misc();
	test_running_reason_ids();
	test_engine_info();
	return (t_done("rm_test"));
}
