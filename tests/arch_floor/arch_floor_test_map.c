/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * arch_floor_test_map.c - the re-probe the sysctls and the mapping of the BAR
 */
/* The flagged list follows the device: a refusal that is accepted later
 * leaves the list, and a re-probe with another verdict replaces it. */
static void
test_reprobe(void)
{
	struct _device *dev;
	const char *line;
	int before_count, before_log;

	/* refused as unreadable, then accepted: the entry is gone */
	dev = make_dev(0x10de, 0x2504, 40, 0, 0, 0x170000a1, BOOT42(0x17, 2),
	    PCIM_CMD_MEMEN);
	dev->alloc_fails = 1;
	before_count = get_int("flagged_count");
	before_log = fake_log_count;
	check_int("unreadable refused", probe(dev, "NVIDIA GeForce RTX 3060"),
	    ENXIO);
	check_int("unreadable counted", get_int("flagged_count"),
	    before_count + 1);
	check_has("unreadable listed", get_flagged(), "pci0:40:0:0");
	dev->alloc_fails = 0;
	check_int("accepted after a refusal", probe(dev, "NVIDIA GeForce RTX 3060"),
	    0);
	check_int("the count goes down", get_int("flagged_count"),
	    before_count);
	check_true(strstr(get_flagged(), "pci0:40:0:0") == NULL,
	    "the accepted device is not listed any more");
	check_int("the accept logs nothing", fake_log_count, before_log + 1);

	/* refused as unreadable, then as TU10x: the entry is replaced */
	dev = make_dev(0x10de, 0x1e84, 41, 0, 0, 0x164000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	dev->alloc_fails = 1;
	before_count = get_int("flagged_count");
	before_log = fake_log_count;
	check_int("unreadable refused first",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	check_int("unreadable counted first", get_int("flagged_count"),
	    before_count + 1);
	dev->alloc_fails = 0;
	check_int("refused as TU10x next",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	check_int("the count does not change", get_int("flagged_count"),
	    before_count + 1);
	check_int("the second verdict is logged", fake_log_count,
	    before_log + 2);
	line = flagged_line("pci0:41:0:0");
	check_has("the line says below-floor", line, "below-floor");
	check_true(strstr(line, "unreadable") == NULL,
	    "the old verdict is gone");
}

static void
test_sysctls(void)
{
	check_int("min_architecture", get_int("min_architecture"), 23);
	check_str("min_architecture_name", get_string("min_architecture_name"),
	    "GA10x");
	check_true(find_oid("flagged_count") != NULL, "flagged_count exists");
	check_true(find_oid("flagged") != NULL, "flagged exists");
	{
		int i;

		for (i = 0; i < noids; i++) {
			if (strcmp(oids[i].name, "enforce_floor") == 0)
				continue;
			check_true((oids[i].flags & CTLFLAG_RD) != 0 &&
			    (oids[i].flags & CTLFLAG_WR) == 0,
			    "every sysctl but enforce_floor is read-only");
		}
	}
	check_true(find_oid("enforce_floor") != NULL, "enforce_floor exists");
	check_true((find_oid("enforce_floor")->flags & CTLFLAG_RD) != 0 &&
	    (find_oid("enforce_floor")->flags & CTLFLAG_WR) != 0,
	    "enforce_floor is read and write");
	check_true(find_oid("flagged")->flags & CTLFLAG_MPSAFE,
	    "flagged handler is MPSAFE");
	check_str("flagged format", find_oid("flagged")->fmt, "A");
	/* the deprecated names answer from the same variable and handler */
	check_true(find_oid("refused_count") != NULL &&
	    find_oid("refused_count")->int_ptr == find_oid("flagged_count")->int_ptr,
	    "refused_count is an alias of flagged_count");
	check_true(find_oid("refused") != NULL &&
	    find_oid("refused")->handler == find_oid("flagged")->handler,
	    "refused is an alias of flagged");
}

/*
 * Let the device attach again: the entry leaves the flagged list, so that
 * the next test reads a list it can see.
 */
static void
release_dev(struct _device *dev)
{
	dev->alloc_fails = 0;
	dev->map_fails = 0;
	dev->bar_size = PAGE_SIZE;
	dev->bar_offset = 0;
	dev->bar_is_ram = 0;
	dev->page[0x000 / 4] = 0x170000a1;
	dev->page[0xA00 / 4] = BOOT42(0x17, 2);
	(void)probe(dev, "NVIDIA test GPU");
}

/*
 * The BAR the register read needs: a BAR that is smaller than PMC_BOOT_42
 * has no PMC_BOOT_42, and the address of the register belongs to something
 * else.  The driver must refuse the device instead of reading there.
 */
static void
test_short_bar(void)
{
	struct _device *dev;
	int before_count = get_int("flagged_count");
	int before_log = fake_log_count;

	dev = make_dev(0x10de, 0x1e84, 50, 0, 0, 0x170000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	/* a BAR of 512 bytes: PMC_BOOT_42 is at 0xA00 and does not fit */
	dev->bar_size = 512;
	check_int("a short BAR refuses the device",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	check_has("the short BAR line", last_log(), "cannot read PMC_BOOT_42");
	check_int("a short BAR maps nothing", dev->maps, 0);
	check_int("a short BAR is counted", get_int("flagged_count"),
	    before_count + 1);
	check_hygiene("a short BAR", dev, 1);
	check_int("the short BAR logged once", fake_log_count, before_log + 1);
	release_dev(dev);
}

/*
 * The mapping of the BAR page can fail: an address space hole has no
 * mapping, and the policy refuses a range that mixes managed RAM with
 * device memory.  The driver must refuse the device and not dereference
 * the NULL the mapping returned.
 */
static void
test_map_fails(void)
{
	struct _device *dev;
	int before_count = get_int("flagged_count");

	/* no mapping for the address */
	dev = make_dev(0x10de, 0x1e84, 51, 0, 0, 0x170000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	dev->map_fails = 1;
	check_int("a failed mapping refuses the device",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	check_has("the failed mapping line", last_log(),
	    "cannot read PMC_BOOT_42");
	check_int("the failed mapping maps nothing", dev->maps, 0);
	check_int("the failed mapping is counted", get_int("flagged_count"),
	    before_count + 1);
	check_hygiene("a failed mapping", dev, 1);
	release_dev(dev);

	/* a range that mixes managed RAM with device memory: the policy
	 * refuses the mapping */
	before_count = get_int("flagged_count");
	dev = make_dev(0x10de, 0x1e84, 52, 0, 0, 0x170000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	dev->bar_is_ram = 1;
	/* the BAR starts in the middle of the page: the range covers the
	 * end of the RAM page and the start of the next one */
	dev->bar_offset = PAGE_SIZE / 2;
	check_int("a mixed range refuses the device",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	check_has("the mixed range line", last_log(), "cannot read PMC_BOOT_42");
	check_int("the mixed range maps nothing", dev->maps, 0);
	check_int("the mixed range is counted", get_int("flagged_count"),
	    before_count + 1);
	check_hygiene("a mixed range", dev, 1);
	release_dev(dev);
}

/*
 * The BAR page is mapped with the attribute the memory-attribute policy of
 * driver/core/memattr asks for: a BAR is device memory (Device-nGnRE on
 * arm64), and a Normal non-cacheable mapping of a PCIe BAR is what this
 * project calls the wrong attribute on arm64.  A BAR that is really managed
 * RAM gets the system policy instead.
 */
static void
test_map_attribute(void)
{
	struct _device *dev;

	dev = make_dev(0x10de, 0x2204, 53, 0, 0, 0x170000a1, BOOT42(0x17, 2),
	    PCIM_CMD_MEMEN);
	check_int("the accepted device", probe(dev, "NVIDIA test GPU"), 0);
#ifdef VM_MEMATTR_DEVICE
	check_int("the BAR is mapped with the device attribute", dev->map_attr,
	    VM_MEMATTR_DEVICE);
#else
	/* amd64: no device attribute exists, uncacheable is its mapping */
	check_int("the BAR is mapped uncacheable where there is no device "
	    "attribute", dev->map_attr, VM_MEMATTR_UNCACHEABLE);
#endif
	check_hygiene("the mapped attribute", dev, 1);

	/* a BAR that is really managed RAM: the system policy */
	dev = make_dev(0x10de, 0x2204, 54, 0, 0, 0x170000a1, BOOT42(0x17, 2),
	    PCIM_CMD_MEMEN);
	dev->bar_is_ram = 1;
	check_int("the RAM device is accepted", probe(dev, "NVIDIA test GPU"), 0);
	check_int("a RAM range is mapped with the system attribute",
	    dev->map_attr, VM_MEMATTR_UNCACHEABLE);
	check_hygiene("the RAM attribute", dev, 1);
}
