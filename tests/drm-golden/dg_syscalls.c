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

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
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
};

void
dg_backend_init(const struct dg_ops **ops, int fake)
{
	(void)fake;
	*ops = &dg_syscalls_ops;
}
