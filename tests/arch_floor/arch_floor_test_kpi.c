/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * arch_floor_test_kpi.c - the fake kernel interfaces and the checks of the test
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
 * (the policy of driver/core/memattr decides which one), and it can fail the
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
