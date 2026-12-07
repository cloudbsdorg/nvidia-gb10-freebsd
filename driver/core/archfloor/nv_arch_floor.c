/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The architecture floor of nvidia.ko.  nvidia_pci_probe()
 * calls nv_arch_floor_probe(), which reads PMC_BOOT_0 and PMC_BOOT_42 from
 * BAR0 the way NVIDIA's own attach path does a little later, and refuses
 * every GPU older than GA10x (RTX 30) with ENXIO, so the device stays unattached and
 * has no dev.nvidia tree.  Each flagged device is recorded once and listed in
 * hw.nvidia.flagged; the decision itself is a pure function (see the header).
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/rman.h>
#include <sys/sysctl.h>

#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>

#include <vm/vm.h>
#include <vm/pmap.h>
#include <vm/vm_phys.h>

#include "nv_memattr.h"
#include "nv_arch_floor.h"

#define NV_ARCH_FLOOR_NVIDIA_VENDOR	0x10de

struct nv_arch_floor_arch {
	unsigned value;
	const char *name;
	const char *prefix;
};

struct nv_arch_floor_fw {
	unsigned architecture;
	unsigned implementation;
	const char *chip;
	const char *image;
	const char *machines;
};

#define NV_ARCH_FLOOR_ARCH_ROW(value, name, prefix)	{ (value), (name), (prefix) },
#define NV_ARCH_FLOOR_FW_ROW(arch, impl, chip, image, machines)	\
	{ (arch), (impl), (chip), (image), (machines) },

static const struct nv_arch_floor_arch nv_arch_floor_arches[] = {
	NV_ARCH_FLOOR_TABLE(NV_ARCH_FLOOR_ARCH_ROW)
	{ 0, NULL, NULL }
};

static const struct nv_arch_floor_fw nv_arch_floor_fws[] = {
	NV_ARCH_FLOOR_FIRMWARE(NV_ARCH_FLOOR_FW_ROW)
	{ 0, 0, NULL, NULL, NULL }
};

/*
 * The keywords of the verdicts, as string macros: the size of a keyword is
 * the size of its text and not the size of a pointer to it.
 */
#define NV_ARCH_FLOOR_KW_ACCEPT		"accept"
#define NV_ARCH_FLOOR_KW_BELOW_FLOOR	"below-floor"
#define NV_ARCH_FLOOR_KW_UNKNOWN		"unknown"
#define NV_ARCH_FLOOR_KW_NO_FIRMWARE	"no-firmware"
#define NV_ARCH_FLOOR_KW_NOT_RESPONDING	"not-responding"
#define NV_ARCH_FLOOR_KW_UNREADABLE	"unreadable"

/*
 * No keyword is longer than not-responding, which is what makes it the
 * bound of the keyword field of the flagged buffer.  The asserts name the
 * longest keyword and not the bound (NV_ARCH_FLOOR_KEYWORD_MAX) on purpose:
 * a bound that is too small has to fail the test, which sees the truncated
 * list, and not the build, so that the test can prove it.
 */
_Static_assert(sizeof(NV_ARCH_FLOOR_KW_ACCEPT) <=
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING),
    "the keyword accept is longer than not-responding");
_Static_assert(sizeof(NV_ARCH_FLOOR_KW_BELOW_FLOOR) <=
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING),
    "the keyword below-floor is longer than not-responding");
_Static_assert(sizeof(NV_ARCH_FLOOR_KW_UNKNOWN) <=
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING),
    "the keyword unknown is longer than not-responding");
_Static_assert(sizeof(NV_ARCH_FLOOR_KW_NO_FIRMWARE) <=
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING),
    "the keyword no-firmware is longer than not-responding");
_Static_assert(sizeof(NV_ARCH_FLOOR_KW_UNREADABLE) <=
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING),
    "the keyword unreadable is longer than not-responding");
_Static_assert(sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING) >=
    sizeof(NV_ARCH_FLOOR_KW_ACCEPT) &&
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING) >=
    sizeof(NV_ARCH_FLOOR_KW_BELOW_FLOOR) &&
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING) >=
    sizeof(NV_ARCH_FLOOR_KW_UNKNOWN) &&
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING) >=
    sizeof(NV_ARCH_FLOOR_KW_NO_FIRMWARE) &&
    sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING) >=
    sizeof(NV_ARCH_FLOOR_KW_UNREADABLE),
    "not-responding is not the longest keyword");

static const char *const nv_arch_floor_keywords[] = {
	[NV_ARCH_FLOOR_ACCEPT] = NV_ARCH_FLOOR_KW_ACCEPT,
	[NV_ARCH_FLOOR_BELOW_FLOOR] = NV_ARCH_FLOOR_KW_BELOW_FLOOR,
	[NV_ARCH_FLOOR_UNKNOWN] = NV_ARCH_FLOOR_KW_UNKNOWN,
	[NV_ARCH_FLOOR_NO_FIRMWARE] = NV_ARCH_FLOOR_KW_NO_FIRMWARE,
	[NV_ARCH_FLOOR_NOT_RESPONDING] = NV_ARCH_FLOOR_KW_NOT_RESPONDING,
	[NV_ARCH_FLOOR_UNREADABLE] = NV_ARCH_FLOOR_KW_UNREADABLE,
};

const char *
nv_arch_floor_keyword(enum nv_arch_floor_verdict verdict)
{
	if ((unsigned)verdict >=
	    sizeof(nv_arch_floor_keywords) / sizeof(nv_arch_floor_keywords[0]))
		return ("unknown");
	return (nv_arch_floor_keywords[verdict]);
}

/*
 * Whether the driver refuses a GPU that is older than the architecture
 * floor: 1 refuses it, 0 reports it and lets the device attach.  The
 * default is 0: the floor is reported, not enforced.  A refusal that is
 * wrong can take the user's GPU away, so the safe default is the behaviour
 * of the driver without the floor.
 *
 * The switch relaxes one verdict only: below-floor.  A device that does not
 * respond, cannot be read, has an architecture the table does not know or
 * lacks the firmware image of this build is refused whatever the switch
 * says: those are not a judgement of the floor, they are a device the
 * driver cannot run.
 *
 * hw.nvidia.enforce_floor is a loader tunable as well as a sysctl: the
 * tunable is read when the module loads, before the first probe.
 */
int nv_arch_floor_enforce = NV_ARCH_FLOOR_ENFORCE_DEFAULT;
TUNABLE_INT("hw.nvidia.enforce_floor", &nv_arch_floor_enforce);

/*
 * Whether a verdict refuses the device.  Only the below-floor verdict
 * depends on the switch.
 */
static int
nv_arch_floor_refuses(enum nv_arch_floor_verdict verdict)
{
	if (verdict == NV_ARCH_FLOOR_ACCEPT)
		return (0);
	if (verdict == NV_ARCH_FLOOR_BELOW_FLOOR)
		return (nv_arch_floor_enforce != 0);
	return (1);
}

/*
 * The end of the message: what the driver did with the device, and for a
 * below-floor GPU that attaches, the switch that decided it.  REFUSED is the
 * outcome of the probe the line is about, not the value of the switch when
 * the line is read: a line says what happened to that device.
 */
static const char *
nv_arch_floor_action_text(int refused)
{
	if (refused)
		return ("; not attaching");
	return ("; hw.nvidia.enforce_floor is 0, so the architecture floor "
	    "is only reported and the device attaches (1 refuses it)");
}

/*
 * Whether MACHINE is one of the space-separated machine architectures of a
 * firmware row: the row says which builds carry the image.
 */
static int
nv_arch_floor_machine_in(const char *machines, const char *machine)
{
	const char *p = machines;

	while (*p != '\0') {
		const char *start;
		size_t len;

		while (*p == ' ')
			p++;
		if (*p == '\0')
			break;
		start = p;
		while (*p != '\0' && *p != ' ')
			p++;
		len = (size_t)(p - start);
		if (len == strlen(machine) &&
		    strncmp(start, machine, len) == 0)
			return (1);
	}
	return (0);
}

/* Whether this build carries the image a firmware row names. */
static int
nv_arch_floor_build_has(const struct nv_arch_floor_fw *fw)
{
	return (nv_arch_floor_machine_in(fw->machines, NV_ARCH_FLOOR_MACHINE));
}

void
nv_arch_floor_decide(uint32_t boot_0, uint32_t boot_42,
    struct nv_arch_floor_decision *decision)
{
	const struct nv_arch_floor_arch *arch;
	const struct nv_arch_floor_fw *fw;

	memset(decision, 0, sizeof(*decision));
	decision->verdict = NV_ARCH_FLOOR_ACCEPT;
	if (boot_0 == NV_ARCH_FLOOR_ALL_ONES &&
	    boot_42 == NV_ARCH_FLOOR_ALL_ONES) {
		decision->verdict = NV_ARCH_FLOOR_NOT_RESPONDING;
		return;
	}
	decision->architecture =
	    (boot_42 >> NV_ARCH_FLOOR_ARCH_SHIFT) & NV_ARCH_FLOOR_ARCH_MASK;
	decision->implementation =
	    (boot_42 >> NV_ARCH_FLOOR_IMPL_SHIFT) & NV_ARCH_FLOOR_IMPL_MASK;
	for (arch = nv_arch_floor_arches; arch->name != NULL; arch++) {
		if (arch->value == decision->architecture) {
			decision->architecture_name = arch->name;
			break;
		}
	}
	if (decision->architecture < NV_ARCH_FLOOR_MIN_ARCHITECTURE) {
		decision->verdict = NV_ARCH_FLOOR_BELOW_FLOOR;
		return;
	}
	if (decision->architecture_name == NULL) {
		decision->verdict = NV_ARCH_FLOOR_UNKNOWN;
		return;
	}
	for (fw = nv_arch_floor_fws; fw->image != NULL; fw++) {
		if (fw->architecture == decision->architecture &&
		    fw->implementation == decision->implementation &&
		    !nv_arch_floor_build_has(fw)) {
			decision->verdict = NV_ARCH_FLOOR_NO_FIRMWARE;
			decision->chip = fw->chip;
			decision->missing_image = fw->image;
			decision->machines = fw->machines;
			return;
		}
	}
}

/*
 * The architecture name as the messages print it.  Every name in the table
 * is a chip family (GA10x, GH100, GB20x), never a marketing name, so a
 * message prints the same string the values carry: there is one name per
 * row and no second name for the floor.
 */
void
nv_arch_floor_format(const struct nv_arch_floor_decision *decision,
    const char *name, uint16_t device_id, char *buf, size_t len)
{
	nv_arch_floor_format_outcome(decision,
	    nv_arch_floor_refuses(decision->verdict), name, device_id, buf,
	    len);
}

void
nv_arch_floor_format_outcome(const struct nv_arch_floor_decision *decision,
    int refused, const char *name, uint16_t device_id, char *buf, size_t len)
{
	const char *who = name != NULL ? name : "NVIDIA GPU";
	const char *action = nv_arch_floor_action_text(refused);

	if (len == 0)
		return;
	switch (decision->verdict) {
	case NV_ARCH_FLOOR_BELOW_FLOOR:
		if (decision->architecture_name != NULL)
			snprintf(buf, len, "%s (0x%04x) is %s; "
			    "this driver supports %s and later%s", who,
			    (unsigned)device_id,
			    decision->architecture_name,
			    NV_ARCH_FLOOR_MIN_ARCHITECTURE_LABEL, action);
		else
			snprintf(buf, len, "%s (0x%04x) is architecture "
			    "0x%02x, older than %s; this driver supports %s "
			    "and later%s", who, (unsigned)device_id,
			    decision->architecture,
			    NV_ARCH_FLOOR_MIN_ARCHITECTURE_NAME,
			    NV_ARCH_FLOOR_MIN_ARCHITECTURE_LABEL, action);
		break;
	case NV_ARCH_FLOOR_UNKNOWN:
		snprintf(buf, len, "%s (0x%04x) reports unknown "
		    "architecture 0x%02x; this driver supports %s and later%s",
		    who, (unsigned)device_id, decision->architecture,
		    NV_ARCH_FLOOR_MIN_ARCHITECTURE_LABEL, action);
		break;
	case NV_ARCH_FLOOR_NO_FIRMWARE:
		snprintf(buf, len, "%s (0x%04x) is %s %s, which needs the %s "
		    "firmware; only the %s build carries it%s", who,
		    (unsigned)device_id,
		    decision->architecture_name != NULL ?
		    decision->architecture_name : "an architecture",
		    decision->chip != NULL ? decision->chip : "chip",
		    decision->missing_image != NULL ?
		    decision->missing_image : "GSP",
		    decision->machines != NULL ?
		    decision->machines : "supported", action);
		break;
	case NV_ARCH_FLOOR_NOT_RESPONDING:
		snprintf(buf, len, "%s (0x%04x) does not respond "
		    "(PMC_BOOT_0 and PMC_BOOT_42 read 0xffffffff)%s",
		    who, (unsigned)device_id, action);
		break;
	case NV_ARCH_FLOOR_UNREADABLE:
		snprintf(buf, len, "%s (0x%04x): cannot read PMC_BOOT_42 "
		    "(BAR0 not available)%s", who,
		    (unsigned)device_id, action);
		break;
	case NV_ARCH_FLOOR_ACCEPT:
	default:
		snprintf(buf, len, "%s (0x%04x) is supported", who,
		    (unsigned)device_id);
		break;
	}
}

/*
 * The flagged devices: the location, the parent, the device id, the verdict
 * and the line, one entry per location the probe flagged.  A fixed array: a
 * probe can run at any time and must not allocate.
 *
 * Every location keeps its verdict here, not only the ones that fit the
 * published list: hw.nvidia.flagged publishes the first
 * NV_ARCH_FLOOR_MAX_FLAGGED entries, and a location past that keeps its
 * verdict too, so that a re-probe of it with another verdict is recorded
 * and logged instead of being lost.  A device that does not fit the array
 * at all is still refused and logged, and counted in flagged_count.
 */
struct nv_arch_floor_flagged {
	char location[NV_ARCH_FLOOR_LOCATION_SIZE];
	char parent[NV_ARCH_FLOOR_NAME_SIZE];
	uint16_t device_id;
	/*
	 * What the line is made from, and the outcome of the probe it is
	 * about (not_attached 1, attached 0).  hw.nvidia.flagged formats the line
	 * from these when it is read.  The outcome is the one of the last
	 * probe: a probe after hw.nvidia.enforce_floor changed records the
	 * new outcome and logs it, so the line is current for the device.
	 */
	struct nv_arch_floor_decision decision;
	int not_attached;
	/*
	 * The line the probe logged, formatted once by
	 * nv_arch_floor_format_outcome().  hw.nvidia.flagged prints this
	 * line, so the log and the sysctl are the same text.
	 */
	char line[NV_ARCH_FLOOR_LINE_SIZE];
};

static struct mtx nv_arch_floor_mtx;
/* MTX_SYSINIT also registers the matching mtx_destroy for module unload. */
MTX_SYSINIT(nv_arch_floor_mtx, &nv_arch_floor_mtx, "nv_arch_floor", MTX_DEF);

static struct nv_arch_floor_flagged
    nv_arch_floor_flagged[NV_ARCH_FLOOR_MAX_LOCATIONS];
static int nv_arch_floor_nflagged;	/* entries in use */
static int nv_arch_floor_flagged_count;	/* recorded plus overflow */

static void
nv_arch_floor_fill(struct nv_arch_floor_flagged *entry, uint16_t device_id,
    const struct nv_arch_floor_decision *decision, int refused,
    const char *line)
{
	entry->device_id = device_id;
	strlcpy(entry->line, line, sizeof(entry->line));
	entry->not_attached = refused;
	entry->decision = *decision;
}

/*
 * Record a refusal.  Returns 1 when the refusal must be logged, 0 when this
 * location was already recorded with the same verdict.  A re-probe with a
 * different verdict, or another outcome (the switch changed between the
 * probes), replaces the entry and is logged again.
 */
static int
nv_arch_floor_record(const char *location, const char *parent,
    uint16_t device_id, const struct nv_arch_floor_decision *decision,
    int refused, const char *line)
{
	struct nv_arch_floor_flagged *entry;
	int changed, i, known;

	changed = 0;
	mtx_lock(&nv_arch_floor_mtx);
	for (i = 0; i < nv_arch_floor_nflagged; i++)
		if (strcmp(nv_arch_floor_flagged[i].location, location) == 0)
			break;
	known = (i < nv_arch_floor_nflagged);
	if (!known) {
		nv_arch_floor_flagged_count++;
		if (nv_arch_floor_nflagged < NV_ARCH_FLOOR_MAX_LOCATIONS) {
			entry = &nv_arch_floor_flagged[nv_arch_floor_nflagged++];
			strlcpy(entry->location, location,
			    sizeof(entry->location));
			strlcpy(entry->parent, parent, sizeof(entry->parent));
			nv_arch_floor_fill(entry, device_id, decision, refused,
			    line);
		}
	} else {
		entry = &nv_arch_floor_flagged[i];
		if (entry->decision.verdict != decision->verdict ||
		    entry->not_attached != refused) {
			strlcpy(entry->parent, parent, sizeof(entry->parent));
			nv_arch_floor_fill(entry, device_id, decision, refused,
			    line);
			changed = 1;
		}
	}
	mtx_unlock(&nv_arch_floor_mtx);
	return (!known || changed);
}

/*
 * Forget a location that attached: it is not a flagged GPU any more.  It
 * leaves the table and flagged_count goes down by one.  A location that is
 * not in the table (past NV_ARCH_FLOOR_MAX_LOCATIONS) is not forgotten and
 * does not count down.
 */
static void
nv_arch_floor_forget(const char *location)
{
	int i, j;

	mtx_lock(&nv_arch_floor_mtx);
	for (i = 0; i < nv_arch_floor_nflagged; i++) {
		if (strcmp(nv_arch_floor_flagged[i].location, location) != 0)
			continue;
		for (j = i; j + 1 < nv_arch_floor_nflagged; j++)
			nv_arch_floor_flagged[j] = nv_arch_floor_flagged[j + 1];
		nv_arch_floor_nflagged--;
		if (nv_arch_floor_flagged_count > 0)
			nv_arch_floor_flagged_count--;
		break;
	}
	mtx_unlock(&nv_arch_floor_mtx);
}

/*
 * Map the BAR page the way the driver's own attach path maps it: through
 * the memory-attribute policy of driver/core/memattr (nv_memattr.h).  A
 * range of device memory is mapped with the device attribute
 * (VM_MEMATTR_DEVICE: Device-nGnRE on arm64; amd64 has no such constant and
 * uses VM_MEMATTR_UNCACHEABLE), and a
 * range that mixes managed system RAM with device memory is refused: no
 * single attribute is right for both halves of it.
 *
 * The request is the uncached one: an uncached BAR request is Device-nGnRE
 * on every arm64 system (a platform write-combining quirk changes the
 * write-combining request only), so the policy needs no quirk flag here.
 *
 * Returns NULL when the range may not be mapped.
 */
static void *
nv_arch_floor_map(vm_paddr_t pa, vm_size_t size)
{
	enum nv_memattr attr;
	unsigned long pages, ram_pages;
	vm_paddr_t p;

	pages = 0;
	ram_pages = 0;
	for (p = pa & ~(vm_paddr_t)(PAGE_SIZE - 1); p < pa + size;
	    p += PAGE_SIZE) {
		pages++;
		if (vm_phys_paddr_to_vm_page(p) != NULL)
			ram_pages++;
	}
	switch (nv_memattr_range_action(nv_memattr_range_class(ram_pages, pages))) {
	case NV_MEMATTR_MAP_SYSTEM_POLICY:
		attr = nv_memattr_ram(NV_MEMATTR_CACHING_UNCACHED);
		break;
	case NV_MEMATTR_MAP_BAR_POLICY:
		attr = nv_memattr_bar(NV_MEMATTR_CACHING_UNCACHED, 0);
		break;
	default: /* NV_MEMATTR_MAP_REFUSE */
		return (NULL);
	}
	switch (attr) {
	case NV_MEMATTR_DEVICE:
#ifdef VM_MEMATTR_DEVICE
		return (pmap_mapdev_attr(pa, size, VM_MEMATTR_DEVICE));
#else
		/* amd64 has no device attribute: uncacheable is its device
		 * mapping. */
		return (pmap_mapdev_attr(pa, size, VM_MEMATTR_UNCACHEABLE));
#endif
	case NV_MEMATTR_NORMAL_NC:
		return (pmap_mapdev_attr(pa, size, VM_MEMATTR_UNCACHEABLE));
	default: /* NV_MEMATTR_INVALID */
		return (NULL);
	}
}

/*
 * Read PMC_BOOT_0 and PMC_BOOT_42 from BAR0.  The sequence is NVIDIA's own
 * (nvidia_alloc_hardware, nvidia_attach and rm_is_supported_device): BAR0 is
 * allocated without RF_ACTIVE, memory decode is switched on, one page is
 * mapped uncached and read.  Everything taken is given back, and decode is
 * switched off again when it was off, so attach finds the device as it was.
 *
 * Three things can go wrong, and each of them refuses the device instead of
 * reading a register that is not there:
 *   - BAR0 cannot be allocated: no BAR0, nothing to read.
 *   - BAR0 is smaller than PMC_BOOT_42 + 4: the address of the register is
 *     outside the BAR, and the value there belongs to something else.
 *   - the page cannot be mapped (no mapping for the address, or a range
 *     the memory-attribute policy refuses): there is nothing to read.
 * Returns ENXIO in all three cases and 0 when both registers were read.
 */
static int
nv_arch_floor_read(device_t dev, uint32_t *boot_0, uint32_t *boot_42)
{
	struct resource *res;
	void *va;
	uint16_t command;
	int rid;

	rid = PCIR_BAR(0);
	res = bus_alloc_resource_any(dev, SYS_RES_MEMORY, &rid, 0);
	if (res == NULL)
		return (ENXIO);
	command = pci_read_config(dev, PCIR_COMMAND, 2);
	/* The read must be inside the BAR: a BAR that is too small has no
	 * PMC_BOOT_42, and the address would name another device's
	 * register. */
	if (rman_get_size(res) < NV_ARCH_FLOOR_PMC_BOOT_42_SIZE) {
		bus_release_resource(dev, SYS_RES_MEMORY, rid, res);
		return (ENXIO);
	}
	pci_enable_io(dev, SYS_RES_MEMORY);
	va = nv_arch_floor_map(rman_get_start(res), PAGE_SIZE);
	if (va == NULL) {
		if ((command & PCIM_CMD_MEMEN) == 0)
			pci_disable_io(dev, SYS_RES_MEMORY);
		bus_release_resource(dev, SYS_RES_MEMORY, rid, res);
		return (ENXIO);
	}
	*boot_0 = *(volatile uint32_t *)((char *)va + NV_ARCH_FLOOR_PMC_BOOT_0);
	*boot_42 = *(volatile uint32_t *)((char *)va + NV_ARCH_FLOOR_PMC_BOOT_42);
	pmap_unmapdev(va, PAGE_SIZE);
	if ((command & PCIM_CMD_MEMEN) == 0)
		pci_disable_io(dev, SYS_RES_MEMORY);
	bus_release_resource(dev, SYS_RES_MEMORY, rid, res);
	return (0);
}

int
nv_arch_floor_probe(device_t dev, const char *name)
{
	struct nv_arch_floor_decision decision;
	char location[NV_ARCH_FLOOR_LOCATION_SIZE];
	char parent[NV_ARCH_FLOOR_NAME_SIZE];
	char line[NV_ARCH_FLOOR_LINE_SIZE];
	uint32_t boot_0, boot_42;
	uint16_t device_id;
	device_t pdev;
	int refused;

	if (pci_get_vendor(dev) != NV_ARCH_FLOOR_NVIDIA_VENDOR)
		return (ENXIO);
	device_id = pci_get_device(dev);
	/*
	 * The parent of the device is the PCI device the driver sits on; its
	 * name unit ("vgapci1") is what pciconf(8) and the devd rule call it,
	 * and it does not change when the probe fails and the unit is freed.
	 */
	parent[0] = '\0';
	pdev = device_get_parent(dev);
	if (pdev != NULL) {
		const char *pname;

		pname = device_get_nameunit(pdev);
		if (pname != NULL)
			strlcpy(parent, pname, sizeof(parent));
	}
	snprintf(location, sizeof(location), "pci%u:%u:%u:%u",
	    (unsigned)pci_get_domain(dev), (unsigned)pci_get_bus(dev),
	    (unsigned)pci_get_slot(dev), (unsigned)pci_get_function(dev));
	if (nv_arch_floor_read(dev, &boot_0, &boot_42) != 0) {
		memset(&decision, 0, sizeof(decision));
		decision.verdict = NV_ARCH_FLOOR_UNREADABLE;
	} else {
		nv_arch_floor_decide(boot_0, boot_42, &decision);
	}
	/* An accepted device is logged by the attach path that follows. */
	if (decision.verdict == NV_ARCH_FLOOR_ACCEPT) {
		/* it is not a flagged GPU any more */
		nv_arch_floor_forget(location);
		return (0);
	}
	refused = nv_arch_floor_refuses(decision.verdict);
	nv_arch_floor_format_outcome(&decision, refused, name, device_id, line,
	    sizeof(line));
	if (nv_arch_floor_record(location, parent, device_id, &decision,
	    refused, line))
		device_printf(pdev != NULL ? pdev : dev, "nvidia: %s\n", line);
	/*
	 * Only the below-floor verdict is relaxed by hw.nvidia.enforce_floor:
	 * while it is 0 (the default) a GPU older than the floor
	 * attaches.  Every other
	 * verdict refuses: a card that does not respond, cannot be read, has
	 * an unknown architecture or lacks its firmware image cannot run.
	 */
	if (!refused)
		return (0);
	return (ENXIO);
}

static int nv_arch_floor_min_architecture = NV_ARCH_FLOOR_MIN_ARCHITECTURE;
static char nv_arch_floor_min_architecture_name[] =
    NV_ARCH_FLOOR_MIN_ARCHITECTURE_NAME;

/*
 * The buffer for hw.nvidia.flagged: one line per flagged device, each
 * "<location> <parent> 0x<id> <keyword> <message>".  The prefix is bounded
 * by the location, the parent name, the device id and the longest keyword,
 * and the message has a size of its own.  The bound of the keyword field is
 * the size of the longest keyword string: sizeof of the keyword macro, and
 * not sizeof of a pointer to it.
 */
#define NV_ARCH_FLOOR_KEYWORD_MAX	sizeof(NV_ARCH_FLOOR_KW_NOT_RESPONDING)

#define NV_ARCH_FLOOR_FLAGGED_BUF \
	((size_t)NV_ARCH_FLOOR_MAX_FLAGGED * \
	    (NV_ARCH_FLOOR_LOCATION_SIZE + NV_ARCH_FLOOR_NAME_SIZE + \
	    sizeof(" 0x0000 ") + NV_ARCH_FLOOR_KEYWORD_MAX + 1 + \
	    NV_ARCH_FLOOR_LINE_SIZE + 1))

static int
nv_arch_floor_sysctl_flagged(SYSCTL_HANDLER_ARGS)
{
	const struct nv_arch_floor_flagged *entry;
	char *buf;
	size_t used, room;
	int error, i, n;

	buf = malloc(NV_ARCH_FLOOR_FLAGGED_BUF, M_TEMP, M_WAITOK | M_ZERO);
	used = 0;
	mtx_lock(&nv_arch_floor_mtx);
	for (i = 0; i < nv_arch_floor_nflagged &&
	    i < NV_ARCH_FLOOR_MAX_FLAGGED; i++) {
		entry = &nv_arch_floor_flagged[i];
		room = NV_ARCH_FLOOR_FLAGGED_BUF - used;
		n = snprintf(buf + used, room, "%s%s %s 0x%04x %s %s",
		    used > 0 ? "\n" : "", entry->location, entry->parent,
		    (unsigned)entry->device_id,
		    nv_arch_floor_keyword(entry->decision.verdict), entry->line);
		if (n < 0 || (size_t)n >= room) {
			used = NV_ARCH_FLOOR_FLAGGED_BUF - 1;
			break;
		}
		used += n;
	}
	mtx_unlock(&nv_arch_floor_mtx);
	error = SYSCTL_OUT(req, buf, used + 1);
	free(buf, M_TEMP);
	return (error);
}

void
nv_arch_floor_sysctl_init(struct sysctl_ctx_list *ctx,
    struct sysctl_oid *parent)
{
	SYSCTL_ADD_INT(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "min_architecture", CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_DYN,
	    &nv_arch_floor_min_architecture, 0,
	    "Lowest PMC_BOOT_42 NVIDIA GPU architecture value the driver "
	    "attaches to");
	SYSCTL_ADD_STRING(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "min_architecture_name", CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_DYN,
	    nv_arch_floor_min_architecture_name,
	    sizeof(nv_arch_floor_min_architecture_name),
	    "Name of the oldest NVIDIA GPU architecture the driver attaches "
	    "to");
	SYSCTL_ADD_INT(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "enforce_floor", CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_WR,
	    &nv_arch_floor_enforce, NV_ARCH_FLOOR_ENFORCE_DEFAULT,
	    "Refuse a GPU older than the architecture floor (1) or report it "
	    "and let the device attach (0, the default); a device that cannot "
	    "run is refused either way. Also a loader tunable");
	SYSCTL_ADD_INT(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "flagged_count", CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_DYN,
	    &nv_arch_floor_flagged_count, 0,
	    "GPUs the probe flagged (refused, or below the floor and only "
	    "reported), including any that did not fit the list");
	SYSCTL_ADD_PROC(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "flagged", CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE |
	    CTLFLAG_DYN, NULL, 0, nv_arch_floor_sysctl_flagged, "A",
	    "GPUs the probe flagged: location, parent, device id, verdict, "
	    "reason");
	/*
	 * The names in earlier builds: hw.nvidia.refused_count and
	 * hw.nvidia.refused.  They are the same values as flagged_count
	 * and flagged, kept so a script written against them still works.
	 */
	SYSCTL_ADD_INT(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "refused_count", CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_DYN,
	    &nv_arch_floor_flagged_count, 0,
	    "Deprecated name of hw.nvidia.flagged_count");
	SYSCTL_ADD_PROC(ctx, SYSCTL_CHILDREN(parent), OID_AUTO,
	    "refused", CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE |
	    CTLFLAG_DYN, NULL, 0, nv_arch_floor_sysctl_flagged, "A",
	    "Deprecated name of hw.nvidia.flagged");
}
