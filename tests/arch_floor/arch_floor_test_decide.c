/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * arch_floor_test_decide.c - the pure decide and format tests the accept path and the flagged buffer
 */
#define FLOOR_TAIL "this driver supports GA10x (RTX 30) and later"
#define NOT_ATTACHING "; not attaching"

/* --- tests --- */

static void
test_pure_decide(void)
{
	struct nv_arch_floor_decision d;
	unsigned arch;

	for (arch = 0; arch < 0x40; arch++) {
		char what[64];

		nv_arch_floor_decide(0x170000a1, BOOT42(arch, 2), &d);
		snprintf(what, sizeof(what), "architecture 0x%02x value", arch);
		check_int(what, d.architecture, arch);
		snprintf(what, sizeof(what), "architecture 0x%02x impl", arch);
		check_int(what, d.implementation, 2);
		snprintf(what, sizeof(what), "architecture 0x%02x floor", arch);
		if (arch < 0x17)
			check_int(what, d.verdict, NV_ARCH_FLOOR_BELOW_FLOOR);
		else if (arch <= 0x1b)
			check_true(d.verdict == NV_ARCH_FLOOR_ACCEPT, what);
		else
			check_int(what, d.verdict, NV_ARCH_FLOOR_UNKNOWN);
	}
	nv_arch_floor_decide(0, BOOT42(0x16, 4), &d);
	check_str("TU10x name", d.architecture_name, "TU10x");
	nv_arch_floor_decide(0, BOOT42(0x0e, 4), &d);
	check_true(d.architecture_name == NULL, "unnamed older has no name");
	check_int("unnamed older is below the floor", d.verdict,
	    NV_ARCH_FLOOR_BELOW_FLOOR);
	nv_arch_floor_decide(NV_ARCH_FLOOR_ALL_ONES, NV_ARCH_FLOOR_ALL_ONES, &d);
	check_int("all ones", d.verdict, NV_ARCH_FLOOR_NOT_RESPONDING);
	nv_arch_floor_decide(0x170000a1, NV_ARCH_FLOOR_ALL_ONES, &d);
	check_int("only BOOT_42 all ones is unknown", d.verdict,
	    NV_ARCH_FLOOR_UNKNOWN);
	nv_arch_floor_decide(NV_ARCH_FLOOR_ALL_ONES, BOOT42(0x17, 2), &d);
	check_true(d.verdict == NV_ARCH_FLOOR_ACCEPT,
	    "only BOOT_0 all ones with a valid BOOT_42 is accepted");
	nv_arch_floor_decide(0, BOOT42(0x17, 0), &d);
	if (strcmp(NV_ARCH_FLOOR_MACHINE, "amd64") == 0) {
		check_true(d.verdict == NV_ARCH_FLOOR_ACCEPT,
		    "GA100 with the image is accepted");
	} else {
		check_int("GA100 without the image", d.verdict,
		    NV_ARCH_FLOOR_NO_FIRMWARE);
		check_str("missing image", d.missing_image, "gsp_tu10x");
		check_str("missing image chip", d.chip, "GA100");
		check_str("missing image machines", d.machines, "amd64");
	}
	nv_arch_floor_decide(0, BOOT42(0x17, 2), &d);
	check_true(d.verdict == NV_ARCH_FLOOR_ACCEPT && d.missing_image == NULL,
	    "GA102 needs no image this build lacks");
	check_str("keyword accept",
	    nv_arch_floor_keyword(NV_ARCH_FLOOR_ACCEPT), "accept");
	check_str("keyword below-floor",
	    nv_arch_floor_keyword(NV_ARCH_FLOOR_BELOW_FLOOR), "below-floor");
	check_str("keyword unknown",
	    nv_arch_floor_keyword(NV_ARCH_FLOOR_UNKNOWN), "unknown");
	check_str("keyword no-firmware",
	    nv_arch_floor_keyword(NV_ARCH_FLOOR_NO_FIRMWARE), "no-firmware");
	check_str("keyword not-responding",
	    nv_arch_floor_keyword(NV_ARCH_FLOOR_NOT_RESPONDING),
	    "not-responding");
	check_str("keyword unreadable",
	    nv_arch_floor_keyword(NV_ARCH_FLOOR_UNREADABLE), "unreadable");
}

static void
test_pure_format(void)
{
	struct nv_arch_floor_decision d;
	char buf[NV_ARCH_FLOOR_LINE_SIZE];
	char small[24];
	char guarded[40];

	nv_arch_floor_decide(0, BOOT42(0x16, 4), &d);
	nv_arch_floor_format(&d, "NVIDIA GeForce RTX 2070 SUPER", 0x1e84, buf,
	    sizeof(buf));
	check_str("format TU10x", buf,
	    "NVIDIA GeForce RTX 2070 SUPER (0x1e84) is TU10x; "
	    FLOOR_TAIL NOT_ATTACHING);
	nv_arch_floor_decide(0, BOOT42(0x0e, 4), &d);
	nv_arch_floor_format(&d, "NVIDIA GeForce GT 710", 0x0fc6, buf,
	    sizeof(buf));
	check_str("format unnamed older", buf,
	    "NVIDIA GeForce GT 710 (0x0fc6) is architecture 0x0e, older than "
	    "GA10x; " FLOOR_TAIL NOT_ATTACHING);
	nv_arch_floor_decide(0, BOOT42(0x1f, 0), &d);
	nv_arch_floor_format(&d, "NVIDIA Future", 0x9999, buf, sizeof(buf));
	check_str("format unknown", buf,
	    "NVIDIA Future (0x9999) reports unknown architecture 0x1f; "
	    FLOOR_TAIL NOT_ATTACHING);
	memset(&d, 0, sizeof(d));
	d.verdict = NV_ARCH_FLOOR_NO_FIRMWARE;
	d.architecture = 0x17;
	d.architecture_name = "GA10x";
	d.chip = "GA100";
	d.missing_image = "gsp_tu10x";
	d.machines = "amd64";
	nv_arch_floor_format(&d, "NVIDIA A100-SXM4-40GB", 0x20b0, buf,
	    sizeof(buf));
	check_str("format no firmware", buf,
	    "NVIDIA A100-SXM4-40GB (0x20b0) is GA10x GA100, which needs the "
	    "gsp_tu10x firmware; only the amd64 build carries it"
	    NOT_ATTACHING);
	nv_arch_floor_decide(NV_ARCH_FLOOR_ALL_ONES, NV_ARCH_FLOOR_ALL_ONES, &d);
	nv_arch_floor_format(&d, "NVIDIA GeForce RTX 3060", 0x2504, buf,
	    sizeof(buf));
	check_str("format not responding", buf,
	    "NVIDIA GeForce RTX 3060 (0x2504) does not respond (PMC_BOOT_0 and "
	    "PMC_BOOT_42 read 0xffffffff); not attaching");
	memset(&d, 0, sizeof(d));
	d.verdict = NV_ARCH_FLOOR_UNREADABLE;
	nv_arch_floor_format(&d, NULL, 0x2504, buf, sizeof(buf));
	check_str("format unreadable, NULL name", buf,
	    "NVIDIA GPU (0x2504): cannot read PMC_BOOT_42 (BAR0 not available); "
	    "not attaching");

	nv_arch_floor_decide(0, BOOT42(0x16, 4), &d);
	memset(guarded, 'X', sizeof(guarded));
	nv_arch_floor_format(&d, "NVIDIA GeForce RTX 2070 SUPER", 0x1e84,
	    guarded, 16);
	check_int("truncated output is NUL terminated", guarded[15], 0);
	check_int("truncation does not write past len", guarded[16], 'X');
	memset(guarded, 'X', sizeof(guarded));
	nv_arch_floor_format(&d, "x", 1, guarded, 0);
	check_int("len 0 writes nothing", guarded[0], 'X');
	nv_arch_floor_format(&d, "NVIDIA GeForce RTX 2070 SUPER", 0x1e84, small,
	    sizeof(small));
	check_int("small buffer terminated", (int)strlen(small),
	    (int)sizeof(small) - 1);
	check_true(strchr(buf, '\n') == NULL, "no newline in a line");

	/* the outcome the line is about: refused, or attached */
	nv_arch_floor_decide(0, BOOT42(0x16, 4), &d);
	nv_arch_floor_format_outcome(&d, 1, "NVIDIA GeForce RTX 2070 SUPER",
	    0x1e84, buf, sizeof(buf));
	check_true(ends_with(buf, NOT_ATTACHING),
	    "a refused outcome ends with not attaching");
	nv_arch_floor_format_outcome(&d, 0, "NVIDIA GeForce RTX 2070 SUPER",
	    0x1e84, buf, sizeof(buf));
	check_true(ends_with(buf, "so the architecture floor is only reported "
	    "and the device attaches (1 refuses it)"),
	    "an attached outcome names the switch and what 1 does");
	nv_arch_floor_format_outcome(&d, 0, NULL, 0x1e84, guarded, 0);
	check_int("outcome len 0 writes nothing", guarded[0], 'X');
}

static void
test_accept(const char *label, uint16_t id, uint32_t boot_42, int bus)
{
	struct _device *dev;
	char what[96];
	int before = fake_log_count;

	dev = make_dev(0x10de, id, bus, 0, 0, 0x170000a1, boot_42,
	    PCIM_CMD_MEMEN);
	snprintf(what, sizeof(what), "%s accepted", label);
	check_int(what, probe(dev, "NVIDIA test GPU"), 0);
	snprintf(what, sizeof(what), "%s: nothing logged", label);
	check_int(what, fake_log_count, before);
	check_hygiene(label, dev, 1);
	dev = make_dev(0x10de, id, bus, 1, 0, 0x170000a1, boot_42, 0);
	snprintf(what, sizeof(what), "%s accepted with decode off", label);
	check_int(what, probe(dev, "NVIDIA test GPU"), 0);
	check_hygiene(what, dev, 1);
	check_int(what, dev->enables, 1);
	check_int(what, dev->disables, 1);
}

/*
 * The flagged list at its worst case: every one of the 16 entries as long
 * as the fields allow, so the buffer the list is written into has to hold
 * all of it.  The accounting of that buffer reserves
 * NV_ARCH_FLOOR_LOCATION_SIZE bytes for the location,
 * NV_ARCH_FLOOR_NAME_SIZE for the parent and NV_ARCH_FLOOR_LINE_SIZE for
 * the message, and not-responding is the longest keyword.  The fake's
 * location numbers and parent names are wider than the real ones, so a
 * line can fill every field: the real PCI bus and slot numbers are 8-bit
 * and never get that far, but the buffer has to hold what it can be given.
 */
static void
test_flagged_buffer(void)
{
	struct nv_arch_floor_decision d;
	struct _device *dev[NV_ARCH_FLOOR_MAX_FLAGGED];
	char name[256];
	char location[NV_ARCH_FLOOR_LOCATION_SIZE];
	char parent[NV_ARCH_FLOOR_NAME_SIZE];
	char message[NV_ARCH_FLOOR_LINE_SIZE];
	char want[512];
	const char *flagged;
	int i, last, logs_before;

	last = NV_ARCH_FLOOR_MAX_FLAGGED - 1;
	logs_before = fake_log_count;
	memset(name, 'N', sizeof(name) - 1);
	name[sizeof(name) - 1] = '\0';
	for (i = 0; i < NV_ARCH_FLOOR_MAX_FLAGGED; i++) {
		dev[i] = make_dev(0x10de, 0x2504, -1, -1, -1,
		    NV_ARCH_FLOOR_ALL_ONES, NV_ARCH_FLOOR_ALL_ONES,
		    PCIM_CMD_MEMEN);
		/* a distinct location that fills the 32-byte buffer */
		dev[i]->domain = -1 - i;
		/* a parent name that fills the 16-byte buffer */
		snprintf(dev[i]->parent->nameunit,
		    sizeof(dev[i]->parent->nameunit), "vgapci%09d", i);
		check_int("the buffer test refuses", probe(dev[i], name), ENXIO);
		check_hygiene("the buffer test", dev[i], 1);
	}
	/* the last entry, as the driver wrote it */
	snprintf(location, sizeof(location), "pci%u:%u:%u:%u",
	    (unsigned)dev[last]->domain, (unsigned)dev[last]->bus,
	    (unsigned)dev[last]->slot, (unsigned)dev[last]->function);
	snprintf(parent, sizeof(parent), "%s", dev[last]->parent->nameunit);
	nv_arch_floor_decide(NV_ARCH_FLOOR_ALL_ONES, NV_ARCH_FLOOR_ALL_ONES, &d);
	nv_arch_floor_format(&d, name, 0x2504, message, sizeof(message));
	/* every field is full */
	check_int("the location fills its buffer", (int)strlen(location),
	    NV_ARCH_FLOOR_LOCATION_SIZE - 1);
	check_int("the parent fills its buffer", (int)strlen(parent),
	    NV_ARCH_FLOOR_NAME_SIZE - 1);
	check_int("the message fills its buffer", (int)strlen(message),
	    NV_ARCH_FLOOR_LINE_SIZE - 1);
	snprintf(want, sizeof(want), "%s %s 0x%04x %s %s", location, parent,
	    0x2504, "not-responding", message);
	flagged = get_flagged();
	check_int("the flagged list holds every line", count_lines(flagged),
	    NV_ARCH_FLOOR_MAX_FLAGGED);
	check_int("the flagged list holds every byte", (int)strlen(flagged),
	    NV_ARCH_FLOOR_MAX_FLAGGED * (int)strlen(want) +
	    NV_ARCH_FLOOR_MAX_FLAGGED - 1);
	check_true(ends_with(flagged, want),
	    "the last line of the flagged list is truncated");
	/*
	 * The tables are global: let the devices attach again, so the tests
	 * that follow see an empty list.
	 */
	for (i = 0; i < NV_ARCH_FLOOR_MAX_FLAGGED; i++) {
		dev[i]->page[0x000 / 4] = 0x170000a1;
		dev[i]->page[0xA00 / 4] = BOOT42(0x17, 2);
		check_int("the buffer test releases", probe(dev[i], name), 0);
	}
	fake_log_count = logs_before;
	check_int("the flagged list is empty again", get_int("flagged_count"),
	    0);
	check_str("the flagged list is empty again", get_flagged(), "");
}
