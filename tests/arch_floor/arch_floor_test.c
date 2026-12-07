/*
 * Behavioural test of driver/core/archfloor/nv_arch_floor.c against the fake
 * kernel interfaces of fake_kpi.h.  Built three times by
 * tests/arch_floor_test.sh: with the machine architecture of <machine/param.h>
 * (the default), with "amd64" and with "aarch64".
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/sysctl.h>

#include <signal.h>
#include <unistd.h>

#include "nv_arch_floor.h"

struct _device *fake_devices[128];
int fake_ndevices;
int fake_mutex_held;
int fake_failures;
int fake_log_count;
char fake_log[64][512];
int fake_malloc_outstanding;
struct malloc_type fake_m_temp;

static int checks;
static int test_failures;

/* the loader tunables the source registered (see TUNABLE_INT in the fake) */
#define MAX_TUNABLES 4
static const char *tunable_names[MAX_TUNABLES];
static int *tunable_ptrs[MAX_TUNABLES];
static int ntunables;

void
fake_tunable_register(const char *name, int *ptr)
{
	if (ntunables >= MAX_TUNABLES) {
		printf("FAIL the source registers more loader tunables than "
		    "the test keeps (%d)\n", MAX_TUNABLES);
		test_failures++;
		return;
	}
	tunable_names[ntunables] = name;
	tunable_ptrs[ntunables++] = ptr;
}

static int *
find_tunable(const char *name)
{
	int i;

	for (i = 0; i < ntunables; i++)
		if (strcmp(tunable_names[i], name) == 0)
			return (tunable_ptrs[i]);
	return (NULL);
}

void
fake_fail(const char *what)
{
	fake_failures++;
	printf("FAIL fake KPI: %s\n", what);
}

static void
check_true(int condition, const char *what)
{
	checks++;
	if (!condition) {
		test_failures++;
		printf("FAIL %s\n", what);
	}
}

static void
check_int(const char *what, long got, long want)
{
	checks++;
	if (got != want) {
		test_failures++;
		printf("FAIL %s: got %ld, want %ld\n", what, got, want);
	}
}

static void
check_str(const char *what, const char *got, const char *want)
{
	checks++;
	if (got == NULL) {
		test_failures++;
		printf("FAIL %s: got NULL, want <%s>\n", what, want);
		return;
	}
	if (strcmp(got, want) != 0) {
		test_failures++;
		printf("FAIL %s: got <%s>, want <%s>\n", what, got, want);
	}
}

static void
check_has(const char *what, const char *got, const char *want)
{
	checks++;
	if (got == NULL || strstr(got, want) == NULL) {
		test_failures++;
		printf("FAIL %s: <%s> does not contain <%s>\n", what,
		    got != NULL ? got : "(null)", want);
	}
}

/*
 * A mapping that failed is a NULL the driver must not dereference: the
 * kernel would panic in the probe of the first NVIDIA card on the machine.
 * The fault is caught here, so that the test reports the defect instead of
 * dying with it.
 */
static const char segv_msg[] =
    "FAIL the driver dereferenced a mapping that failed\n";

static void
segv_handler(int sig)
{
	(void)sig;
	(void)write(2, segv_msg, sizeof(segv_msg) - 1);
	_exit(1);
}

/* --- fake KPI --- */

static struct _device *
find_by_pa(uintptr_t pa)
{
	int i;

	for (i = 0; i < fake_ndevices; i++)
		if (pa >= (uintptr_t)fake_devices[i]->page &&
		    pa < (uintptr_t)fake_devices[i]->page +
		    sizeof(fake_devices[i]->page))
			return (fake_devices[i]);
	return (NULL);
}

static void
sleep_check(const char *what)
{
	if (fake_mutex_held)
		fake_fail(what);
}

struct resource *
fake_bus_alloc_resource_any(device_t dev, int type, int *rid, u_int flags)
{
	sleep_check("bus_alloc_resource_any under a mutex");
	dev->touched = 1;
	dev->alloc_flags = (int)flags;
	dev->alloc_rid = *rid;
	if (type != SYS_RES_MEMORY)
		fake_fail("allocation of a non-memory resource");
	if (dev->alloc_fails)
		return (NULL);
	dev->allocs++;
	dev->live_res++;
	dev->res.start = (rman_res_t)(uintptr_t)dev->page + dev->bar_offset;
	dev->res.size = dev->bar_size;
	return (&dev->res);
}

int
fake_bus_release_resource(device_t dev, int type, int rid, struct resource *r)
{
	sleep_check("bus_release_resource under a mutex");
	if (type != SYS_RES_MEMORY || r != &dev->res || dev->live_res <= 0)
		fake_fail("bad bus_release_resource");
	dev->release_rid = rid;
	dev->releases++;
	dev->live_res--;
	return (0);
}

uint32_t
fake_pci_read_config(device_t dev, int reg, int width)
{
	if (reg != PCIR_COMMAND || width != 2)
		fake_fail("pci_read_config of something but the command register");
	return (dev->command);
}

void
fake_pci_enable_io(device_t dev, int space)
{
	if (space != SYS_RES_MEMORY)
		fake_fail("pci_enable_io of a non-memory space");
	dev->enables++;
	dev->command |= PCIM_CMD_MEMEN;
}

void
fake_pci_disable_io(device_t dev, int space)
{
	if (space != SYS_RES_MEMORY)
		fake_fail("pci_disable_io of a non-memory space");
	dev->disables++;
	dev->command &= (uint16_t)~PCIM_CMD_MEMEN;
}

/*
 * The mapping the driver asks for: it names the memory attribute it wants
 * (the policy of driver/platform/nvidia/gb10/memattr decides which one), and it can fail the
 * way a hole in the address space fails.
 */
void *
fake_pmap_mapdev_attr(uintptr_t pa, size_t len, int attr)
{
	struct _device *dev = find_by_pa(pa);

	if (dev == NULL || dev->live_res <= 0) {
		fake_fail("pmap_mapdev_attr of an address that is not an "
		    "allocated BAR");
		return (NULL);
	}
	dev->map_attr = attr;
	if (dev->map_fails)
		return (NULL);
	dev->maps++;
	dev->live_map++;
	dev->map_len = len;
	/* real hardware answers all ones while memory decode is off */
	return ((dev->command & PCIM_CMD_MEMEN) ?
	    (void *)((uintptr_t)dev->page + dev->bar_offset) :
	    (void *)dev->ones);
}

/*
 * The page walk of the memory-attribute policy: a page the VM system
 * manages as system RAM has a page, a device BAR has none.  Only the first
 * page of the BAR is RAM: a range that reaches into the next page mixes
 * managed RAM with device memory, and the policy refuses that.
 */
void *
fake_vm_phys_paddr_to_vm_page(uintptr_t pa)
{
	struct _device *dev = find_by_pa(pa);

	if (dev == NULL || !dev->bar_is_ram)
		return (NULL);
	if (pa != (uintptr_t)dev->page)
		return (NULL);
	return ((void *)dev->page);
}

void
fake_pmap_unmapdev(void *va, size_t len)
{
	int i;

	for (i = 0; i < fake_ndevices; i++) {
		struct _device *dev = fake_devices[i];

		if ((uintptr_t)va >= (uintptr_t)dev->page &&
		    (uintptr_t)va < (uintptr_t)dev->page +
		    sizeof(dev->page)) {
			dev->unmaps++;
			dev->live_map--;
			dev->unmap_len = len;
			return;
		}
		if (va == (void *)dev->ones) {
			dev->unmaps++;
			dev->live_map--;
			dev->unmap_len = len;
			return;
		}
	}
	fake_fail("pmap_unmapdev of an unknown mapping");
}

int
fake_device_printf(device_t dev, const char *fmt, ...)
{
	va_list ap;
	char buf[400];
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (fake_log_count >= 64) {
		fake_fail("log capacity");
		return (0);
	}
	/* the kernel prints the name unit of the device it is given */
	snprintf(fake_log[fake_log_count], sizeof(fake_log[0]), "%s: %s",
	    dev->nameunit, buf);
	fake_log_count++;
	return (n);
}

void
fake_mtx_lock(struct mtx *m)
{
	if (m->locked)
		fake_fail("recursive mtx_lock");
	m->locked = 1;
	fake_mutex_held++;
}

void
fake_mtx_unlock(struct mtx *m)
{
	if (!m->locked)
		fake_fail("mtx_unlock of an unlocked mutex");
	m->locked = 0;
	fake_mutex_held--;
}

void *
fake_malloc(size_t size, struct malloc_type *type, int flags)
{
	(void)type;
	sleep_check("malloc under a mutex");
	if (!(flags & M_WAITOK))
		fake_fail("malloc without M_WAITOK");
	fake_malloc_outstanding++;
	return (calloc(1, size));
}

void
fake_free(void *p, struct malloc_type *type)
{
	(void)type;
	fake_malloc_outstanding--;
	(free)(p);
}

#define MAX_OIDS 16
static struct sysctl_oid oids[MAX_OIDS];
static int noids;

static struct sysctl_oid *
new_oid(const char *name, int kind, int flags)
{
	struct sysctl_oid *oid;

	if (noids >= MAX_OIDS) {
		fake_fail("sysctl capacity");
		return (&oids[0]);
	}
	oid = &oids[noids++];
	memset(oid, 0, sizeof(*oid));
	oid->name = name;
	oid->kind = kind;
	oid->flags = flags;
	return (oid);
}

struct sysctl_oid *
fake_add_int(struct sysctl_oid *parent, const char *name, int flags, int *ptr)
{
	struct sysctl_oid *oid = new_oid(name, 1, flags);

	(void)parent;
	oid->int_ptr = ptr;
	return (oid);
}

struct sysctl_oid *
fake_add_string(struct sysctl_oid *parent, const char *name, int flags,
    char *ptr)
{
	struct sysctl_oid *oid = new_oid(name, 2, flags);

	(void)parent;
	oid->str_ptr = ptr;
	return (oid);
}

struct sysctl_oid *
fake_add_proc(struct sysctl_oid *parent, const char *name, int flags,
    fake_handler handler, const char *fmt)
{
	struct sysctl_oid *oid = new_oid(name, 3, flags);

	(void)parent;
	oid->handler = handler;
	oid->fmt = fmt;
	return (oid);
}

int
fake_sysctl_out(struct sysctl_req *req, const void *ptr, size_t len)
{
	sleep_check("SYSCTL_OUT under a mutex");
	if (req->outlen + len > sizeof(req->out)) {
		fake_fail("sysctl output capacity");
		return (ENOMEM);
	}
	memcpy(req->out + req->outlen, ptr, len);
	req->outlen += len;
	return (0);
}

/* --- test helpers --- */

static struct _device pool[256];
static int npool;

/* the parents: the PCI devices the driver sits on */
static struct _device parents[256];
static int nparents;

static struct _device *
make_dev(uint16_t vendor, uint16_t device_id, int bus, int slot, int function,
    uint32_t boot_0, uint32_t boot_42, uint16_t command)
{
	struct _device *dev, *parent;

	if (npool >= (int)(sizeof(pool) / sizeof(pool[0])) ||
	    nparents >= (int)(sizeof(parents) / sizeof(parents[0]))) {
		printf("FAIL device pool exhausted\n");
		exit(2);
	}
	dev = &pool[npool++];
	memset(dev, 0, sizeof(*dev));
	dev->vendor = vendor;
	dev->device_id = device_id;
	dev->bus = bus;
	dev->slot = slot;
	dev->function = function;
	dev->command = command;
	dev->command_initial = command;
	/* BAR0 is a page by default: the read of PMC_BOOT_42 fits in it */
	dev->bar_size = PAGE_SIZE;
	/* the register offsets are written out: the header is under test */
	dev->page[0x000 / 4] = boot_0;
	dev->page[0xA00 / 4] = boot_42;
	memset(dev->ones, 0xff, sizeof(dev->ones));
	/* the parent: the PCI device, with the name pciconf gives it */
	parent = &parents[nparents++];
	memset(parent, 0, sizeof(*parent));
	snprintf(parent->nameunit, sizeof(parent->nameunit), "vgapci%d",
	    nparents);
	dev->parent = parent;
	fake_devices[fake_ndevices++] = dev;
	return (dev);
}

/* The name of the PCI device the driver sits on: "vgapci1". */
static const char *
parent_name(struct _device *dev)
{
	if (dev->parent == NULL)
		return ("");
	return (dev->parent->nameunit);
}

#define BOOT42(arch, impl) \
	((uint32_t)(((arch) << 24) | ((impl) << 20) | 0x000a1000))

static int
probe(struct _device *dev, const char *name)
{
	return (nv_arch_floor_probe(dev, name));
}

/* Nothing the probe took may be left behind, whatever the verdict. */
static void
check_hygiene(const char *what, struct _device *dev, int expect_alloc_tried)
{
	char msg[160];

#define HY(text) (snprintf(msg, sizeof(msg), "%s: %s", what, text), msg)
	check_int(HY("allocations released"), dev->allocs, dev->releases);
	check_int(HY("no live resource"), dev->live_res, 0);
	check_int(HY("mappings unmapped"), dev->maps, dev->unmaps);
	check_int(HY("no live mapping"), dev->live_map, 0);
	check_int(HY("memory decode as before"), dev->command,
	    dev->command_initial);
	check_int(HY("mutex not held"), fake_mutex_held, 0);
	check_int(HY("no outstanding malloc"), fake_malloc_outstanding, 0);
	if (expect_alloc_tried) {
		check_int(HY("allocation flags are 0"), dev->alloc_flags, 0);
		check_int(HY("allocation rid is BAR0"), dev->alloc_rid,
		    PCIR_BAR(0));
		if (dev->allocs > 0) {
			check_int(HY("release rid is BAR0"), dev->release_rid,
			    PCIR_BAR(0));
			if (dev->maps > 0) {
				check_int(HY("mapped length is PAGE_SIZE"),
				    (long)dev->map_len, PAGE_SIZE);
				check_int(HY("unmapped length is PAGE_SIZE"),
				    (long)dev->unmap_len, PAGE_SIZE);
				check_int(HY("one mapping per allocation"),
				    dev->maps, dev->allocs);
			}
		}
	} else {
		check_int(HY("not touched"), dev->touched, 0);
		check_int(HY("no mapping"), dev->maps, 0);
		check_int(HY("no decode change"),
		    dev->enables + dev->disables, 0);
	}
#undef HY
}

static struct sysctl_oid *
find_oid(const char *name)
{
	int i;

	for (i = 0; i < noids; i++)
		if (strcmp(oids[i].name, name) == 0)
			return (&oids[i]);
	return (NULL);
}

static int
get_int(const char *name)
{
	struct sysctl_oid *oid = find_oid(name);

	if (oid == NULL || oid->kind != 1) {
		test_failures++;
		printf("FAIL sysctl %s is not an int\n", name);
		return (-1);
	}
	return (*oid->int_ptr);
}

static const char *
get_string(const char *name)
{
	struct sysctl_oid *oid = find_oid(name);

	if (oid == NULL || oid->kind != 2) {
		test_failures++;
		printf("FAIL sysctl %s is not a string\n", name);
		return ("");
	}
	return (oid->str_ptr);
}

static const char *
get_flagged(void)
{
	static struct sysctl_req req;
	struct sysctl_oid *oid = find_oid("flagged");

	memset(&req, 0, sizeof(req));
	if (oid == NULL || oid->kind != 3 || oid->handler == NULL) {
		test_failures++;
		printf("FAIL sysctl flagged is not a handler\n");
		return ("");
	}
	check_int("flagged handler returns 0",
	    oid->handler(oid, NULL, 0, &req), 0);
	check_true(req.outlen > 0 && req.out[req.outlen - 1] == '\0',
	    "flagged output is NUL terminated");
	return (req.out);
}

/* The line of the flagged list that names LOCATION, or an empty string. */
static const char *
flagged_line(const char *location)
{
	static char line[512];
	const char *all, *s, *end;

	all = get_flagged();
	if (all == NULL || *all == '\0')
		return ("");
	s = strstr(all, location);
	if (s == NULL || (s != all && s[-1] != '\n'))
		return ("");
	end = strchr(s, '\n');
	if (end == NULL)
		end = s + strlen(s);
	snprintf(line, sizeof(line), "%.*s", (int)(end - s), s);
	return (line);
}

static int
count_lines(const char *s)
{
	int n = *s ? 1 : 0;

	for (; *s; s++)
		if (*s == '\n')
			n++;
	return (n);
}

/* Whether S ends with SUFFIX. */
static int
ends_with(const char *s, const char *suffix)
{
	size_t ls = strlen(s), lx = strlen(suffix);

	return (ls >= lx && strcmp(s + ls - lx, suffix) == 0);
}

static const char *
last_log(void)
{
	return (fake_log_count > 0 ? fake_log[fake_log_count - 1] : "");
}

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
 * driver/platform/nvidia/gb10/memattr asks for: a BAR is device memory (Device-nGnRE on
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

/*
 * hw.nvidia.enforce_floor is a loader tunable: the module registers it when
 * it loads (the fake records the registration before main runs, as the
 * loader reads the environment before any probe), and the variable it sets
 * is the one the probe reads and the sysctl shows.
 */
static void
test_tunable(void)
{
	struct _device *dev;
	int *tunable = find_tunable("hw.nvidia.enforce_floor");

	check_true(tunable != NULL,
	    "hw.nvidia.enforce_floor is registered as a loader tunable");
	if (tunable == NULL)
		return;
	check_true(tunable == find_oid("enforce_floor")->int_ptr,
	    "the loader tunable sets the variable the sysctl shows");
	check_true(find_tunable("hw.nvidia.no_such_tunable") == NULL,
	    "an unknown tunable is not registered");
	*tunable = 0;
	dev = make_dev(0x10de, 0x1e84, 76, 0, 0, 0x164000a1, BOOT42(0x16, 4),
	    PCIM_CMD_MEMEN);
	check_int("a tunable of 0 lets a below-floor GPU attach",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), 0);
	*tunable = 1;
	check_int("a tunable of 1 refuses the same GPU",
	    probe(dev, "NVIDIA GeForce RTX 2070 SUPER"), ENXIO);
	release_dev(dev);
}

/*
 * A location past the published list keeps its verdict: the 17th refused
 * GPU is counted, and a re-probe of it with another verdict is recorded
 * and logged.
 */
static void
test_overflow_verdict(void)
{
	struct _device *dev[NV_ARCH_FLOOR_MAX_FLAGGED + 2];
	int i, before_count, before_log;

	before_count = get_int("flagged_count");
	before_log = fake_log_count;
	for (i = 0; i < NV_ARCH_FLOOR_MAX_FLAGGED + 2; i++) {
		dev[i] = make_dev(0x10de, 0x1e84, 60 + i, 0, 0, 0x164000a1,
		    BOOT42(0x16, 4), PCIM_CMD_MEMEN);
		/* the ones past the published list are unreadable */
		if (i >= NV_ARCH_FLOOR_MAX_FLAGGED)
			dev[i]->alloc_fails = 1;
		check_int("the overflow device refused", probe(dev[i], "NVIDIA T"),
		    ENXIO);
	}
	check_int("every overflow device counted", get_int("flagged_count"),
	    before_count + NV_ARCH_FLOOR_MAX_FLAGGED + 2);
	check_int("the published list is bounded", count_lines(get_flagged()),
	    NV_ARCH_FLOOR_MAX_FLAGGED);
	/* the 17th device: its verdict changes, and the change is logged */
	dev[NV_ARCH_FLOOR_MAX_FLAGGED]->alloc_fails = 0;
	check_int("the 17th device refused again",
	    probe(dev[NV_ARCH_FLOOR_MAX_FLAGGED], "NVIDIA T"), ENXIO);
	check_int("the changed verdict of the 17th device is logged",
	    fake_log_count, before_log + NV_ARCH_FLOOR_MAX_FLAGGED + 3);
	/* the 17th device was in the table: it is not counted a second time
	 * (a table of the published size only would count it again) */
	check_int("the 17th device is not counted twice", get_int("flagged_count"),
	    before_count + NV_ARCH_FLOOR_MAX_FLAGGED + 2);
	/* and a third probe with the same verdict logs nothing: the verdict
	 * was stored, not forgotten */
	check_int("the 17th device refused a third time",
	    probe(dev[NV_ARCH_FLOOR_MAX_FLAGGED], "NVIDIA T"), ENXIO);
	check_int("the same verdict of the 17th device is not logged again",
	    fake_log_count, before_log + NV_ARCH_FLOOR_MAX_FLAGGED + 3);
	check_has("the changed verdict is below-floor", last_log(),
	    "is TU10x");
	for (i = 0; i < NV_ARCH_FLOOR_MAX_FLAGGED + 2; i++)
		release_dev(dev[i]);
}

int
main(void)
{
	struct sysctl_oid parent;
	struct sysctl_ctx_list ctx;

	setvbuf(stdout, NULL, _IOLBF, 0);
	(void)signal(SIGSEGV, segv_handler);
	memset(&parent, 0, sizeof(parent));
	nv_arch_floor_sysctl_init(&ctx, &parent);
	check_int("no refused devices at first", get_int("flagged_count"), 0);
	check_str("flagged is empty at first", get_flagged(), "");
	check_int("the floor is not enforced by default",
	    get_int("enforce_floor"), 0);
	/*
	 * The rest of the tests run with the floor enforced: that is the
	 * behaviour the driver has when the refusal has been proven.
	 * test_enforce() covers the other mode.
	 */
	if (find_oid("enforce_floor") != NULL)
		*find_oid("enforce_floor")->int_ptr = 1;

	test_pure_decide();
	test_pure_format();

	test_accept("GA102", 0x2204, BOOT42(0x17, 2), 1);
	test_accept("AD102", 0x2684, BOOT42(0x19, 2), 1);
	test_accept("GB206", 0x2d04, BOOT42(0x1b, 6), 1);
	test_accept("GB10", 0x2e12, BOOT42(0x1b, 0xb), 1);
	test_accept("datacentre GB10x", 0x2901, BOOT42(0x1a, 0), 1);
	check_int("accepted devices recorded nothing", get_int("flagged_count"),
	    0);
	check_str("flagged still empty", get_flagged(), "");
	check_int("accepted devices logged nothing", fake_log_count, 0);

	/*
	 * The tests of the read and of the floor's switch come before the
	 * ones that fill the flagged list: they read the list, and it has
	 * to have room.
	 */
	test_short_bar();
	test_map_fails();
	test_map_attribute();
	test_enforce();
	test_enforce_off_other_refusals();
	test_tunable();
	test_overflow_verdict();
	/* the tests below count the log lines from the first one */
	fake_log_count = 0;

	test_flagged_buffer();

	test_refusals();
	test_refusals_decode();
	test_ga100();
	test_reprobe();
	test_overflow();
	test_sysctls();

	check_int("fake KPI failures", fake_failures, 0);
	if (test_failures != 0) {
		printf("arch_floor_test: FAIL (%d of %d checks)\n", test_failures,
		    checks);
		return (1);
	}
	printf("arch_floor_test: ok (%d checks, machine=%s)\n", checks,
	    NV_ARCH_FLOOR_MACHINE);
	return (0);
}
