/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * arch_floor_test_helpers.c - the device pool the sysctl lookups and the log helpers
 */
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
