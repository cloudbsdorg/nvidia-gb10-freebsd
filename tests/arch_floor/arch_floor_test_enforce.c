/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * arch_floor_test_enforce.c - the floor reported and not enforced and the refusals that stay
 */
/*
 * The floor is reported, not enforced, until a test boot has proved the
 * read on the hardware: a GPU below the floor attaches while
 * hw.nvidia.enforce_floor is 0, and does not attach when it is 1.
 */
static void
test_enforce(void)
{
	struct _device *dev, *reported;
	int before_count, before_log;

	/* not enforced: the verdict is reported and the device attaches */
	*find_oid("enforce_floor")->int_ptr = 0;
	before_count = get_int("flagged_count");
	reported = make_dev(0x10de, 0x1e84, 55, 0, 0, 0x164000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	check_int("a GPU below the floor attaches while it is not enforced",
	    probe(reported, "NVIDIA GeForce RTX 2070 SUPER"), 0);
	check_has("the reported line names the switch", last_log(),
	    "hw.nvidia.enforce_floor is 0, so the architecture floor is only "
	    "reported and the device attaches (1 refuses it)");
	check_int("the reported GPU is counted", get_int("flagged_count"),
	    before_count + 1);
	check_has("the reported GPU is listed", get_flagged(), "pci0:55:0:0");
	check_has("the reported GPU has its verdict", get_flagged(),
	    " below-floor ");
	check_hygiene("the reported GPU", reported, 1);

	/*
	 * The listed line says what happened to that device: flipping the
	 * switch does not make an attached device read "not attaching".  A
	 * probe after the flip is a new outcome: it is logged, the line is
	 * replaced, and the count does not change.
	 */
	*find_oid("enforce_floor")->int_ptr = 1;
	check_has("the listed line of an attached device still says it attaches",
	    flagged_line("pci0:55:0:0"), "the device attaches");
	check_true(strstr(flagged_line("pci0:55:0:0"), NOT_ATTACHING) == NULL,
	    "the attached device is not listed as not attaching");
	before_log = fake_log_count;
	before_count = get_int("flagged_count");
	check_int("the same GPU is refused when the switch is set and it is "
	    "probed again", probe(reported, "NVIDIA GeForce RTX 2070 SUPER"),
	    ENXIO);
	check_int("the changed outcome is logged", fake_log_count,
	    before_log + 1);
	check_has("the logged line says it is not attaching", last_log(),
	    NOT_ATTACHING);
	check_has("the listed line follows the probe",
	    flagged_line("pci0:55:0:0"), NOT_ATTACHING);
	check_int("the changed outcome does not count the GPU again",
	    get_int("flagged_count"), before_count);
	*find_oid("enforce_floor")->int_ptr = 0;
	check_has("a refused device keeps saying it was refused after the "
	    "switch is cleared", flagged_line("pci0:55:0:0"), NOT_ATTACHING);
	check_int("the GPU attaches when it is probed with the switch cleared",
	    probe(reported, "NVIDIA GeForce RTX 2070 SUPER"), 0);
	check_has("the listed line follows that probe too",
	    flagged_line("pci0:55:0:0"), "hw.nvidia.enforce_floor is 0");
	check_int("the same outcome is not logged twice", fake_log_count,
	    before_log + 2);
	check_int("the same outcome again attaches",
	    probe(reported, "NVIDIA GeForce RTX 2070 SUPER"), 0);
	check_int("the same outcome again logs nothing", fake_log_count,
	    before_log + 2);

	/* enforced: the same GPU does not attach */
	*find_oid("enforce_floor")->int_ptr = 1;
	before_count = get_int("flagged_count");
	dev = make_dev(0x10de, 0x1e84, 56, 0, 0, 0x164000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	check_int("a GPU below the floor is refused while it is enforced",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	check_has("the enforced line", last_log(), "; not attaching");
	check_int("the enforced GPU is counted", get_int("flagged_count"),
	    before_count + 1);
	release_dev(dev);
	release_dev(reported);
}

/*
 * The switch relaxes the below-floor verdict and no other: a card that does
 * not respond, cannot be read, has an unknown architecture or lacks its
 * firmware image is refused while the floor is not enforced.  Each refusal
 * path of the probe is driven here with the switch at 0.
 */
static void
test_enforce_off_other_refusals(void)
{
	struct _device *dev, *devs[8];
	int before_count, i, n = 0;

	*find_oid("enforce_floor")->int_ptr = 0;
	before_count = get_int("flagged_count");

	dev = make_dev(0x10de, 0x2504, 70, 0, 0, NV_ARCH_FLOOR_ALL_ONES,
	    NV_ARCH_FLOOR_ALL_ONES, PCIM_CMD_MEMEN);
	check_int("a dead card is refused with the floor not enforced",
	    probe(dev, "NVIDIA GeForce RTX 3060"), ENXIO);
	check_has("the dead card line", last_log(), "does not respond");
	check_has("the dead card line says it is not attaching", last_log(),
	    NOT_ATTACHING);
	check_hygiene("dead card, floor not enforced", dev, 1);
	devs[n++] = dev;

	dev = make_dev(0x10de, 0x7778, 71, 0, 0, 0x1f4000a1, BOOT42(0x1f, 0),
	    PCIM_CMD_MEMEN);
	check_int("an unknown architecture is refused with the floor not "
	    "enforced", probe(dev, NULL), ENXIO);
	check_has("the unknown architecture line", last_log(),
	    "unknown architecture 0x1f");
	check_hygiene("unknown architecture, floor not enforced", dev, 1);
	devs[n++] = dev;

	dev = make_dev(0x10de, 0x2504, 72, 0, 0, 0x170000a1, BOOT42(0x17, 2),
	    PCIM_CMD_MEMEN);
	dev->alloc_fails = 1;
	check_int("an unreadable card is refused with the floor not enforced",
	    probe(dev, "NVIDIA GeForce RTX 3060"), ENXIO);
	check_has("the unreadable line", last_log(), "cannot read PMC_BOOT_42");
	devs[n++] = dev;

	dev = make_dev(0x10de, 0x2504, 73, 0, 0, 0x170000a1, BOOT42(0x17, 2),
	    PCIM_CMD_MEMEN);
	dev->bar_size = 0x100;
	check_int("a short BAR is refused with the floor not enforced",
	    probe(dev, "NVIDIA GeForce RTX 3060"), ENXIO);
	check_hygiene("short BAR, floor not enforced", dev, 1);
	devs[n++] = dev;

	dev = make_dev(0x10de, 0x2504, 74, 0, 0, 0x170000a1, BOOT42(0x17, 2),
	    PCIM_CMD_MEMEN);
	dev->map_fails = 1;
	check_int("a failed mapping is refused with the floor not enforced",
	    probe(dev, "NVIDIA GeForce RTX 3060"), ENXIO);
	check_hygiene("failed mapping, floor not enforced", dev, 1);
	devs[n++] = dev;

	dev = make_dev(0x10de, 0x20b0, 75, 0, 0, 0x170000a1, BOOT42(0x17, 0),
	    PCIM_CMD_MEMEN);
	if (strcmp(NV_ARCH_FLOOR_MACHINE, "amd64") == 0) {
		check_int("GA100 attaches on amd64 with the image",
		    probe(dev, "NVIDIA A100-SXM4-40GB"), 0);
	} else {
		check_int("GA100 without the image is refused with the floor "
		    "not enforced", probe(dev, "NVIDIA A100-SXM4-40GB"),
		    ENXIO);
		check_has("the GA100 line", last_log(), "needs the gsp_tu10x");
		check_has("the GA100 line says it is not attaching", last_log(),
		    NOT_ATTACHING);
	}
	devs[n++] = dev;

	/* six paths, the GA100 among them only where the build lacks its image */
	check_int("every refusal was counted once", get_int("flagged_count"),
	    before_count + (strcmp(NV_ARCH_FLOOR_MACHINE, "amd64") == 0 ? 5 : 6));
	for (i = 0; i < n; i++)
		release_dev(devs[i]);
	*find_oid("enforce_floor")->int_ptr = 1;
}
