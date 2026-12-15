/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_syscalls.c - drm-golden(8) on a real host: /dev/dri, open, ioctl, read,
 * mmap and the modeset knob (Track #2381).
 */

#include "dg.h"

#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysctl.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
static int
is_drm_node(const char *name)
{
	const char *p;
	int digits = 0;

	if (strncmp(name, "card", 4) == 0) {
		p = name + 4;
	} else if (strncmp(name, "renderD", 7) == 0) {
		p = name + 7;
	} else {
		return (0);
	}
	for (; *p != '\0'; p++) {
		if (*p < '0' || *p > '9')
			return (0);
		digits++;
	}
	return (digits > 0);
}

static int
scan_nodes(struct dg_node_ref *out, int max)
{
	DIR *dir;
	struct dirent *ent;
	int n = 0;
	int i, j;

	dir = opendir("/dev/dri");
	if (dir == NULL)
		return (-1);
	while ((ent = readdir(dir)) != NULL && n < max) {
		if (!is_drm_node(ent->d_name))
			continue;
		snprintf(out[n].name, sizeof(out[n].name), "%s", ent->d_name);
		snprintf(out[n].path, sizeof(out[n].path), "/dev/dri/%s",
		    ent->d_name);
		out[n].uid = out[n].gid = out[n].mode = 0;
		n++;
	}
	closedir(dir);
	/* A stable order, so a fixture does not depend on readdir's order. */
	for (i = 1; i < n; i++) {
		struct dg_node_ref key = out[i];

		for (j = i - 1; j >= 0 && strcmp(out[j].name, key.name) > 0; j--)
			out[j + 1] = out[j];
		out[j + 1] = key;
	}
	return (n);
}

static int
stat_node(const char *path, struct dg_node_ref *out)
{
	struct stat st;

	if (stat(path, &st) != 0)
		return (-1);
	out->uid = (unsigned)st.st_uid;
	out->gid = (unsigned)st.st_gid;
	out->mode = (unsigned)(st.st_mode & 07777);
	return (0);
}

static int
open_node(const char *path)
{
	return (open(path, O_RDWR | O_CLOEXEC));
}

static int
close_node(int fd)
{
	return (close(fd));
}

static int
node_ioctl(int fd, unsigned long req, void *arg)
{
	return (ioctl(fd, req, arg));
}

static long
node_read(int fd, void *buf, size_t len)
{
	ssize_t got;

	do {
		got = read(fd, buf, len);
	} while (got < 0 && errno == EINTR);
	return ((long)got);
}

static void *
node_mmap(void *addr, size_t len, int prot, int flags, int fd, uint64_t off)
{
	return (mmap(addr, len, prot, flags, fd, (off_t)off));
}

static int
node_poll(int fd, int timeout_ms)
{
	struct pollfd pfd;

	pfd.fd = fd;
	pfd.events = POLLIN;
	pfd.revents = 0;
	return (poll(&pfd, 1, timeout_ms));
}

static int
node_munmap(void *addr, size_t len)
{
	return (munmap(addr, len));
}

/*
 * The PCI facts the host exposes when GET_UNIQUE answers nothing.  A DRM node
 * N has sysctl dev.drm.N.PCI_ID ("vendor:device"); a display device has
 * dev.vgapci.U.%location (dbsf=pciD:B:S:F) and .%pnpinfo (vendor= device=).
 * Nothing is fixed here: the unit of a node comes from what /dev/dri links to,
 * and the devices are read as the host has them.
 */
#define PCI_UNITS_MAX		64	/* the vgapci units looked at */
#define PCI_TEXT		256
#define PCI_ID_FORMAT		"%04x:%04x"

/* The unit number a node is known by: the last component of what the node
 * links to (card0 -> ../drm/0), else the digits of its own name. */
static int
node_unit(const char *path, char *unit, size_t len)
{
	char target[DG_MAX_PATH];
	const char *base;
	ssize_t n = readlink(path, target, sizeof(target) - 1);

	if (n > 0) {
		target[n] = '\0';
		base = strrchr(target, '/');
		base = base != NULL ? base + 1 : target;
	} else {
		base = strrchr(path, '/');
		base = base != NULL ? base + 1 : path;
		base += strcspn(base, "0123456789");
	}
	if (*base == '\0' || strspn(base, "0123456789") != strlen(base) ||
	    strlen(base) >= len)
		return (-1);
	snprintf(unit, len, "%s", base);
	return (0);
}

static int
node_pci_id(const char *path, char *out, size_t outlen)
{
	char unit[DG_MAX_NAME], name[DG_MAX_PATH], text[DG_MAX_NAME];
	size_t len = sizeof(text) - 1;

	if (node_unit(path, unit, sizeof(unit)) != 0)
		return (-1);
	snprintf(name, sizeof(name), "dev.drm.%s.PCI_ID", unit);
	memset(text, 0, sizeof(text));
	if (sysctlbyname(name, text, &len, NULL, 0) != 0 || text[0] == '\0')
		return (-1);
	snprintf(out, outlen, "%s", text);
	return (0);
}

/* One vgapci unit's location and ids; -1 when the unit is not there. */
static int
vga_unit(unsigned unit, unsigned loc[4], unsigned *vendor, unsigned *device)
{
	char name[DG_MAX_PATH], location[PCI_TEXT], pnp[PCI_TEXT];
	size_t len = sizeof(location) - 1;

	memset(location, 0, sizeof(location));
	memset(pnp, 0, sizeof(pnp));
	snprintf(name, sizeof(name), "dev.vgapci.%u.%%location", unit);
	if (sysctlbyname(name, location, &len, NULL, 0) != 0)
		return (-1);
	len = sizeof(pnp) - 1;
	snprintf(name, sizeof(name), "dev.vgapci.%u.%%pnpinfo", unit);
	if (sysctlbyname(name, pnp, &len, NULL, 0) != 0)
		return (-1);
	if (dg_pci_location_parse(location, &loc[0], &loc[1], &loc[2],
	    &loc[3]) != 0 || dg_pnp_field(pnp, "vendor", vendor) != 0 ||
	    dg_pnp_field(pnp, "device", device) != 0)
		return (-1);
	return (0);
}

static int
bus_pci_id(const char *busid, char *out, size_t outlen, int *same)
{
	unsigned want[4], loc[4], vendor, device;
	unsigned found_vendor = 0, found_device = 0;
	unsigned units[PCI_UNITS_MAX][2];
	int nunits = 0, found = 0, i;
	unsigned u;

	if (sscanf(busid, "%x:%x:%x.%x", &want[0], &want[1], &want[2],
	    &want[3]) != 4)
		return (-1);
	for (u = 0; u < PCI_UNITS_MAX; u++) {
		if (vga_unit(u, loc, &vendor, &device) != 0)
			continue;
		units[nunits][0] = vendor;
		units[nunits][1] = device;
		nunits++;
		if (memcmp(loc, want, sizeof(want)) == 0) {
			found = 1;
			found_vendor = vendor;
			found_device = device;
		}
	}
	if (!found)
		return (-1);
	snprintf(out, outlen, PCI_ID_FORMAT, found_vendor, found_device);
	*same = 0;
	for (i = 0; i < nunits; i++)
		if (units[i][0] == found_vendor && units[i][1] == found_device)
			(*same)++;
	return (0);
}

const struct dg_ops dg_syscalls_ops = {
	.name = "syscalls",
	.fake = 0,
	.scan = scan_nodes,
	.stat_node = stat_node,
	.open = open_node,
	.close = close_node,
	.ioctl = node_ioctl,
	.read = node_read,
	.poll = node_poll,
	.mmap = node_mmap,
	.munmap = node_munmap,
	.node_pci_id = node_pci_id,
	.bus_pci_id = bus_pci_id,
};

void
dg_backend_init(const struct dg_ops **ops, int fake)
{
	(void)fake;
	*ops = &dg_syscalls_ops;
}
