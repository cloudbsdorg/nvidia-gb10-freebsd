/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * arch_floor_test_refusals.c - the refusals the decode the GA100 and the overflow
 */
static void
test_refusals(void)
{
	struct _device *dev;
	const char *flagged;
	char want[512];

	/* TU10x TU104 */
	dev = make_dev(0x10de, 0x1e84, 3, 0, 0, 0x164000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	check_int("TU10x refused", probe(dev, "NVIDIA GeForce RTX 2070 SUPER"),
	    ENXIO);
	check_int("TU10x logged once", fake_log_count, 1);
	snprintf(want, sizeof(want),
	    "%s: nvidia: NVIDIA GeForce RTX 2070 SUPER (0x1e84) is TU10x; "
	    FLOOR_TAIL NOT_ATTACHING "\n", parent_name(dev));
	check_str("TU10x log line", last_log(), want);
	check_hygiene("TU10x", dev, 1);
	check_int("flagged_count 1", get_int("flagged_count"), 1);
	flagged = get_flagged();
	snprintf(want, sizeof(want),
	    "pci0:3:0:0 %s 0x1e84 below-floor "
	    "NVIDIA GeForce RTX 2070 SUPER (0x1e84) is TU10x; "
	    FLOOR_TAIL NOT_ATTACHING, parent_name(dev));
	check_str("flagged one line", flagged, want);

	/* the same location again: one log line, one entry */
	check_int("TU10x refused again",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	check_int("re-probe logs nothing new", fake_log_count, 1);
	check_int("re-probe counts once", get_int("flagged_count"), 1);
	check_int("re-probe adds no line", count_lines(get_flagged()), 1);
	check_hygiene("TU10x re-probe", dev, 1);

	/* GP10x GP104 at another location */
	dev = make_dev(0x10de, 0x1b80, 4, 0, 0, 0x134000a1, BOOT42(0x13, 4),
	    PCIM_CMD_MEMEN);
	check_int("GP10x refused", probe(dev, "NVIDIA GeForce GTX 1080"), ENXIO);
	check_int("GP10x logged", fake_log_count, 2);
	check_has("GP10x line", last_log(),
	    "(0x1b80) is GP10x; " FLOOR_TAIL NOT_ATTACHING);
	check_int("two locations count two", get_int("flagged_count"), 2);
	flagged = get_flagged();
	check_int("two lines", count_lines(flagged), 2);
	snprintf(want, sizeof(want),
	    "\npci0:4:0:0 %s 0x1b80 below-floor "
	    "NVIDIA GeForce GTX 1080 (0x1b80)", parent_name(dev));
	check_has("second line", flagged, want);

	/* AMODEL */
	dev = make_dev(0x10de, 0x7777, 5, 0, 0, 0x1f4000a1, BOOT42(0x1f, 0),
	    PCIM_CMD_MEMEN);
	check_int("AMODEL refused", probe(dev, NULL), ENXIO);
	check_has("AMODEL line", last_log(),
	    "NVIDIA GPU (0x7777) reports unknown architecture 0x1f");
	check_hygiene("AMODEL", dev, 1);
	check_has("AMODEL keyword", get_flagged(), " 0x7777 unknown ");

	/* fallen off the bus */
	dev = make_dev(0x10de, 0x2504, 6, 0, 0, NV_ARCH_FLOOR_ALL_ONES,
	    NV_ARCH_FLOOR_ALL_ONES, PCIM_CMD_MEMEN);
	check_int("dead card refused", probe(dev, "NVIDIA GeForce RTX 3060"),
	    ENXIO);
	check_has("dead card line", last_log(), "does not respond");
	check_hygiene("dead card", dev, 1);
	check_has("dead card keyword", get_flagged(), " 0x2504 not-responding ");

	/* accepted with decode off: the decode is given back */
	dev = make_dev(0x10de, 0x2504, 6, 1, 0, 0x170000a1, BOOT42(0x17, 2), 0);
	check_int("accepted with decode off first", probe(dev, "x"), 0);
	check_hygiene("decode off", dev, 1);
	check_int("decode off enabled decode", dev->enables, 1);
	check_int("decode off gave the decode back", dev->disables, 1);

}

/* The refusals that depend on the decode state and on BAR0 itself. */
static void
test_refusals_decode(void)
{
	struct _device *dev;
	int count;

	/* decode off and a dead card: all ones, and the decode is given back */
	dev = make_dev(0x10de, 0x2504, 6, 2, 0, NV_ARCH_FLOOR_ALL_ONES,
	    NV_ARCH_FLOOR_ALL_ONES, 0);
	check_int("dead card with decode off refused",
	    probe(dev, "NVIDIA GeForce RTX 3060"), ENXIO);
	check_has("dead card with decode off line", last_log(),
	    "does not respond");
	check_hygiene("dead card with decode off", dev, 1);
	check_int("dead card with decode off enabled decode", dev->enables,
	    1);
	check_int("dead card with decode off gave the decode back",
	    dev->disables, 1);

	/* BAR0 cannot be allocated */
	dev = make_dev(0x10de, 0x2504, 7, 0, 0, 0x170000a1, BOOT42(0x17, 2),
	    PCIM_CMD_MEMEN);
	dev->alloc_fails = 1;
	check_int("unreadable refused", probe(dev, "NVIDIA GeForce RTX 3060"),
	    ENXIO);
	check_has("unreadable line", last_log(),
	    "cannot read PMC_BOOT_42 (BAR0 not available); not attaching");
	check_int("unreadable took nothing", dev->allocs, 0);
	check_int("unreadable mapped nothing", dev->maps, 0);
	check_int("unreadable changed no decode", dev->enables + dev->disables,
	    0);
	check_int("unreadable memory decode as before", dev->command,
	    dev->command_initial);
	check_has("unreadable keyword", get_flagged(), " 0x2504 unreadable ");

	/* a device of another vendor: nothing at all */
	count = fake_log_count;
	dev = make_dev(0x1002, 0x7480, 8, 0, 0, 0x164000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	check_int("non-NVIDIA refused", probe(dev, "AMD Radeon"), ENXIO);
	check_int("non-NVIDIA logs nothing", fake_log_count, count);
	check_hygiene("non-NVIDIA", dev, 0);
	check_true(strstr(get_flagged(), "pci0:8:0:0") == NULL,
	    "non-NVIDIA is not recorded");
}

static void
test_ga100(void)
{
	struct _device *dev = make_dev(0x10de, 0x20b0, 2, 0, 0, 0x170000a1,
	    BOOT42(0x17, 0), PCIM_CMD_MEMEN);
	char want[512];
	int before = get_int("flagged_count");
	int rc = probe(dev, "NVIDIA A100-SXM4-40GB");

	check_hygiene("GA100", dev, 1);
	if (strcmp(NV_ARCH_FLOOR_MACHINE, "amd64") == 0) {
		check_int("GA100 accepted with the image", rc, 0);
		check_int("GA100 recorded nothing", get_int("flagged_count"),
		    before);
	} else {
		check_int("GA100 refused without the image", rc, ENXIO);
		check_has("GA100 line", last_log(),
		    "(0x20b0) is GA10x GA100, which needs the gsp_tu10x "
		    "firmware; only the amd64 build carries it" NOT_ATTACHING);
		snprintf(want, sizeof(want), "pci0:2:0:0 %s 0x20b0 no-firmware ",
		    parent_name(dev));
		check_has("GA100 keyword", get_flagged(), want);
		check_int("GA100 counted", get_int("flagged_count"), before + 1);
	}
}

static void
test_overflow(void)
{
	struct _device *dev, *seventeenth = NULL;
	int i, before_count, before_log;

	before_count = get_int("flagged_count");
	before_log = fake_log_count;
	/* distinct locations on buses 16 and up */
	for (i = 0; i < NV_ARCH_FLOOR_MAX_FLAGGED + 3; i++) {
		dev = make_dev(0x10de, 0x1e84, 16 + i, 0, 0, 0x164000a1,
		    BOOT42(0x16, 4), PCIM_CMD_MEMEN);
		if (i == NV_ARCH_FLOOR_MAX_FLAGGED)
			seventeenth = dev;
		check_int("overflow device refused", probe(dev, "NVIDIA T"),
		    ENXIO);
		check_hygiene("overflow device", dev, 1);
	}
	check_int("every refusal logged", fake_log_count - before_log,
	    NV_ARCH_FLOOR_MAX_FLAGGED + 3);
	check_int("overflow is counted", get_int("flagged_count"),
	    before_count + NV_ARCH_FLOOR_MAX_FLAGGED + 3);
	check_int("array is bounded", count_lines(get_flagged()),
	    NV_ARCH_FLOOR_MAX_FLAGGED);
	/* the 17th device did not fit the list: it is still counted and
	 * logged once, and a re-probe changes neither */
	check_int("the 17th device refused again",
	    probe(seventeenth, "NVIDIA T"), ENXIO);
	check_int("the 17th device logs nothing new", fake_log_count,
	    before_log + NV_ARCH_FLOOR_MAX_FLAGGED + 3);
	check_int("the 17th device counts once", get_int("flagged_count"),
	    before_count + NV_ARCH_FLOOR_MAX_FLAGGED + 3);
}
