/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_osinfo.c - what only the OS layer knows: sysctls, versions and PCI
 *   locations.
 */
#include <sys/param.h>
#include <sys/ioctl.h>

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <class/cla06c.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

#include "nvrm_rm_ops_priv.h"

/* ---- backend ops ------------------------------------------------------- */

/* The host's cache line size, read when the backend opens. */
static void
read_atom_size(nvrm_backend *be);

int
nvrm_rm_probe(void)
{
	return (SYS->access(NVRM_CTL_PATH) == 0);
}

static int
read_int_sysctl(const char *name, int *value)
{
	size_t len = sizeof(*value);

	if (SYS->sysctlbyname(name, value, &len) != 0)
		return (-1);
	return (len == sizeof(*value) ? 0 : -1);
}

static int
read_page_count(const char *name, uint32_t *count)
{
	size_t len = sizeof(*count);

	return (SYS->sysctlbyname(name, count, &len) == 0 &&
	    len == sizeof(*count) ? NVRM_OK : NVRM_E_NOTSUP);
}

/* A shared-memory GPU allocates from managed system pages. Report the
 * current free queue above the VM reserve. Cache reclamation and swap
 * do not count as free physical memory. */
int
nvrm_rm_system_memory(uint64_t *free_bytes, uint64_t *total_bytes)
{
	uint32_t total_pages, free_pages, reserved;
	uint64_t page_bytes = (uint64_t)getpagesize();

	if (read_page_count("vm.stats.vm.v_page_count", &total_pages) != NVRM_OK ||
	    read_page_count("vm.stats.vm.v_free_count", &free_pages) != NVRM_OK ||
	    read_page_count("vm.stats.vm.v_free_reserved", &reserved) != NVRM_OK)
		return (NVRM_E_NOTSUP);
	if (total_pages == 0 || free_pages > total_pages || reserved > total_pages)
		return (NVRM_E_IO);
	*total_bytes = total_pages * page_bytes;
	*free_bytes = free_pages > reserved ?
	    (free_pages - reserved) * page_bytes : 0;
	return (NVRM_OK);
}

static int
read_text_sysctl(const char *name, char *value, size_t size)
{
	size_t len = size;

	memset(value, 0, size);
	if (SYS->sysctlbyname(name, value, &len) != 0)
		return (-1);
	value[size - 1] = '\0';
	return (0);
}

void
nvrm_rm_sync_running_version(nvrm_backend *be)
{
	int reason;

	be->running.source = NVRM_S_OS;
	snprintf(be->running.value, sizeof(be->running.value), "%s",
	    be->driver.string);
	if (be->driver.available) {
		be->running.reason = NVRM_R_NONE;
		return;
	}
	/* the driver version carries its reason as an id; the one helper maps
	 * it */
	reason = nvrm_reason_from_id(be->driver.reason);
	be->running.reason = reason > 0 ? reason : NVRM_R_OS_NOT_REPORTED;
}

/* Return 1 when the complete set of numeric version sysctls was read. */
static int
read_version_sysctls(nvrm_backend *be)
{
	char string[NVRM_VERSION_STRING_MAX + 1];
	char suffix[NVRM_VERSION_SUFFIX_MAX + 1];
	int major, minor, patch, available;
	int ok;

	ok = read_text_sysctl("hw.nvidia.version_string", string,
	    sizeof(string)) == 0;
	if (read_int_sysctl("hw.nvidia.version_major", &major) != 0)
		ok = 0;
	if (read_int_sysctl("hw.nvidia.version_minor", &minor) != 0)
		ok = 0;
	if (read_int_sysctl("hw.nvidia.version_patch", &patch) != 0)
		ok = 0;
	if (read_text_sysctl("hw.nvidia.version_suffix", suffix,
	    sizeof(suffix)) != 0)
		ok = 0;
	if (read_int_sysctl("hw.nvidia.version_available", &available) != 0)
		ok = 0;
	if (!ok)
		return (0);
	if (!available) {
		memset(&be->driver, 0, sizeof(be->driver));
		snprintf(be->driver.string, sizeof(be->driver.string), "%s",
		    string);
		snprintf(be->driver.suffix, sizeof(be->driver.suffix), "%s",
		    suffix);
		be->driver.reason = nvrm_reason_id(NVRM_R_VERSION_UNPARSED);
		return (1);
	}
	if (nvrm_version_parse(string, 10, &be->driver) != 0)
		return (1);
	if ((uint32_t)major != be->driver.parts[0] ||
	    (uint32_t)minor != be->driver.parts[1] ||
	    (uint32_t)patch != be->driver.parts[2] ||
	    strcmp(be->driver.suffix, suffix) != 0) {
		(void)nvrm_version__unparsed(&be->driver);
		be->driver.reason =
		    nvrm_reason_id(NVRM_R_VERSION_INCONSISTENT);
	}
	return (1);
}

static void
read_banner_version(nvrm_backend *be)
{
	char banner[64 * 1024];
	size_t len = 0;

	memset(&be->driver, 0, sizeof(be->driver));
	if (SYS->sysctlbyname(NVRM_SYSCTL_VERSION, NULL, &len) != 0) {
		be->driver.reason = nvrm_reason_id(NVRM_R_OS_NOT_REPORTED);
		return;
	}
	if (len == 0 || len > sizeof(banner)) {
		be->driver.reason = nvrm_reason_id(NVRM_R_VERSION_UNPARSED);
		return;
	}
	if (read_text_sysctl(NVRM_SYSCTL_VERSION, banner, len) != 0) {
		be->driver.reason = nvrm_reason_id(NVRM_R_OS_NOT_REPORTED);
		return;
	}
	if (nvrm_version_find(banner, &be->driver) != 0)
		be->driver.reason = nvrm_reason_id(NVRM_R_VERSION_UNPARSED);
}

/* Parse "dbsf=pciD:B:S:F" (decimal, as the bus driver prints it) out of the
 * %location string of a device.  Returns 0 with the four numbers, or -1 when
 * the string has no dbsf field or the field is not four plain numbers. */
static int
parse_dbsf(const char *text, struct nvrm_unit_loc *loc)
{
	static const char key[] = "dbsf=pci";
	const char *p = strstr(text, key);
	unsigned long long v[DBSF_FIELDS];
	char *end;
	int i;

	/* the key is a whole word, not the tail of a longer one */
	if (p == NULL || (p != text && p[-1] != ' '))
		return (-1);
	p += sizeof(key) - 1;
	for (i = 0; i < DBSF_FIELDS; i++) {
		if (*p < '0' || *p > '9')
			return (-1);
		errno = 0;
		v[i] = strtoull(p, &end, 10);
		if (errno != 0 || v[i] > UINT32_MAX)
			return (-1);
		p = end;
		if (i < DBSF_FIELDS - 1 && *p++ != ':')
			return (-1);
	}
	if (*p != '\0' && *p != ' ')
		return (-1);
	loc->domain = (uint32_t)v[0];
	loc->bus = (uint32_t)v[1];
	loc->slot = (uint32_t)v[2];
	loc->function = (uint32_t)v[3];
	return (0);
}

/* How far up the device tree a unit's location is looked for: the unit, then
 * at most this many parents.  One: nvidia attaches directly under vgapci, the
 * only chain seen on a real host; a deeper walk has no evidence behind it and
 * could take a bridge's location for the GPU's. */
#define NVRM_LOC_PARENTS	1

enum { ULOC_OK, ULOC_ABSENT, ULOC_NONE, ULOC_BAD };

/* "vgapci1" -> "vgapci.1": the sysctl node of a device named as newbus
 * names it (letters, then its unit number).  0, or -1 when it is not so. */
static int
split_devname(const char *dev, char *out, size_t size)
{
	size_t n = strlen(dev), d = n, i;

	while (d > 0 && dev[d - 1] >= '0' && dev[d - 1] <= '9')
		d--;
	if (d == 0 || d == n)
		return (-1);
	for (i = 0; i < d; i++)		/* a name, not a path of nodes */
		if (!isalpha((unsigned char)dev[i]))
			return (-1);
	if (snprintf(out, size, "%.*s.%s", (int)d, dev, dev + d) >= (int)size)
		return (-1);
	return (0);
}

/* A unit or parent that gives no location: for the unit itself that is what
 * kind says (not there, or there with nothing to place it by); for a parent
 * the unit named, it is a failure. */
static int
unplaced(int depth, int kind)
{
	return (depth == 0 ? kind : ULOC_BAD);
}

/* The location of the device whose sysctl node is dev ("nvidia.1",
 * "vgapci.1"): its own %location when it has one, else its parent's, up to
 * NVRM_LOC_PARENTS parents.  nvidia attaches under vgapci, and the PCI
 * location is on the parent: the unit's own is empty.
 *   ULOC_OK    loc is filled
 *   ULOC_ABSENT  there is no such unit
 *   ULOC_NONE  the unit is there with an empty location and no parent to
 *              ask (the library cannot place it, and says so as not
 *              reported)
 *   ULOC_BAD   something was there and could not be read or understood: a
 *              read error other than ENOENT, a location with no dbsf, a
 *              parent that is not named like a device, a parent that cannot
 *              be read or has no location to give, a chain past the cap */
static int
device_location(const char *dev, int depth, struct nvrm_unit_loc *loc)
{
	char name[96], text[NVRM_STR_MAX * 2], parent[NVRM_STR_MAX], node[48];

	snprintf(name, sizeof(name), "dev.%s.%%location", dev);
	if (read_text_sysctl(name, text, sizeof(text)) != 0)
		return (errno == ENOENT ? unplaced(depth, ULOC_ABSENT) :
		    ULOC_BAD);
	if (text[0] != '\0')
		return (parse_dbsf(text, loc) == 0 ? ULOC_OK : ULOC_BAD);
	/* empty: ask the parent */
	snprintf(name, sizeof(name), "dev.%s.%%parent", dev);
	if (read_text_sysctl(name, parent, sizeof(parent)) != 0)
		return (errno == ENOENT ? unplaced(depth, ULOC_NONE) :
		    ULOC_BAD);
	if (parent[0] == '\0')
		return (unplaced(depth, ULOC_NONE));
	if (depth >= NVRM_LOC_PARENTS || split_devname(parent, node,
	    sizeof(node)) != 0)
		return (ULOC_BAD);
	return (device_location(node, depth + 1, loc));
}

/* The PCI location of each dev.nvidia unit, from the bus driver: the PCI
 * function of a GPU is not in any RM control and the OS layer's card list
 * leaves it unset, so the library takes it from the FreeBSD device it
 * already opened.  Units are scanned when the backend opens (one read per
 * run, cached); none is assumed.  A unit that is absent (ENOENT) is not
 * counted; one that is there and cannot be placed, because a read failed
 * any other way or the text is not a location, is counted in unit_bad. */
static void
read_unit_locations(nvrm_backend *be)
{
	char dev[24];
	struct nvrm_unit_loc loc;
	unsigned u;

	be->nunits = be->unit_bad = be->unit_none = 0;
	for (u = 0; u < NV_MAX_DEVICES; u++) {
		snprintf(dev, sizeof(dev), "nvidia.%u", u);
		switch (device_location(dev, 0, &loc)) {
		case ULOC_OK:
			be->units[be->nunits++] = loc;
			break;
		case ULOC_BAD:
			be->unit_bad++;
			break;
		case ULOC_NONE:		/* there, with no location to place it */
			be->unit_none++;
			break;
		default:		/* ULOC_ABSENT */
			break;
		}
	}
}

/* The PCI function of the card whose location is domain:bus:slot: the
 * function of the one unit there.  Two units at one slot are two functions
 * of one device and say nothing about which one is this GPU; a unit whose
 * location could not be read may have been it, or a second function at the
 * same slot, so one such unit makes the answer unusable.  A unit that exists
 * with no location at all (unit_none) may be the card too: it leaves "not
 * reported" alone when nothing matches, and makes a lone match unusable. */
int
nvrm_rm_unit_function(const nvrm_backend *be, const nv_pci_info_t *pci,
    uint64_t *out)
{
	unsigned i, hits = 0;

	for (i = 0; i < be->nunits; i++) {
		if (be->units[i].domain != pci->domain ||
		    be->units[i].bus != pci->bus ||
		    be->units[i].slot != pci->slot)
			continue;
		*out = be->units[i].function;
		hits++;
	}
	if (hits > 1 || be->unit_bad > 0 || (hits == 1 && be->unit_none > 0))
		return (NVRM_R_VALUE_UNUSABLE);
	return (hits == 1 ? 0 : NVRM_R_OS_NOT_REPORTED);
}

void
nvrm_rm_read_sysctls(nvrm_backend *be)
{
	int wc;

	if (read_version_sysctls(be)) {
		nvrm_rm_sync_running_version(be);
	} else {
		read_banner_version(be);
		nvrm_rm_sync_running_version(be);
	}
	if (read_int_sysctl(NVRM_SYSCTL_WC, &wc) == 0) {
		be->wc = wc != 0;
		be->wc_reason = NVRM_R_NONE;
	} else {
		be->wc = 0;
		be->wc_reason = NVRM_R_OS_NOT_REPORTED;
	}
	read_atom_size(be);
	read_unit_locations(be);
}

/*
 * The granularity a flush to the GPU must use: the host's cache line size.
 * The OS layer does not always report one, and the page size is then the
 * answer, because the page size is always a multiple of the cache line
 * size and a flush at that granularity is safe.  The value is read once,
 * at open: a sysctl cannot be read in capability mode.
 */
static void
read_atom_size(nvrm_backend *be)
{
	static const char *const names[] = {
		"hw.dcache.line_size", "hw.icache.line_size"
	};
	size_t i;
	int v;

	for (i = 0; i < nitems(names); i++) {
		if (read_int_sysctl(names[i], &v) == 0 && v > 0) {
			be->atom_size = (uint64_t)v;
			return;
		}
	}
	be->atom_size = (uint64_t)sysconf(_SC_PAGESIZE);
}

void
nvrm_rm_read_rm_api_version(nvrm_backend *be)
{
	nv_ioctl_rm_api_version_t v;

	memset(&v, 0, sizeof(v));
	v.cmd = NV_RM_API_VERSION_CMD_QUERY;
	if (SYS->ioctl(be->fd, IOC_CHECK_VERSION, &v) != 0) {
		be->rm_api.reason = nvrm_reason_id(NVRM_R_OS_CALL_FAILED);
		return;
	}
	v.versionString[sizeof(v.versionString) - 1] = '\0';
	if (v.reply != NV_RM_API_VERSION_REPLY_RECOGNIZED) {
		be->rm_api.reason = nvrm_reason_id(NVRM_R_RM_UNSUPPORTED);
		return;
	}
	(void)nvrm_version_parse(v.versionString, 10, &be->rm_api);
}
