/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_test_pci_cases.h - 3 test cases: pci_function_parent, pci_function, happy of rm_test.  Included by rm_test.c, in order; not a file of its own.
 */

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
	/* Instances unlike the slots, so only the RM's own answer passes. */
	K.device_instance[0] = 5;
	K.device_instance[1] = 2;
	ctx = enum_rm(&rc, err, sizeof(err));
	CHECK_EQ(rc, NVRM_OK);
	CHECK_EQ(nvrm_device_count(ctx), 2);
	for (unsigned i = 0; i < nvrm_device_count(ctx); i++) {
		uint32_t instance;
		nvrm_device *dev = nvrm_device_get(ctx, i);

		CHECK(nvrm_device_rm_instance(dev, &instance));
		/* The scripted GET_ID_INFO_V2 reply carries K.device_instance. */
		CHECK_EQ(instance, K.device_instance[i]);
		CHECK_EQ(nvrm_device_info_get(dev)->rm_gpu_id.value, K.gpu_id[i]);
	}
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
