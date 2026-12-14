/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_node.c - find the NVIDIA card's /dev/dri nodes by PCI bus id, for
 * drm-golden(8) (Track #2381).  Never by number: every node the host has is
 * opened and asked GET_UNIQUE, and only the nodes whose unique is the bus id
 * asked for are recorded.  Two cards whose card numbers are swapped therefore
 * record the right one.
 */

#include "dg.h"

#include <errno.h>
#include <string.h>

static int
node_unique(int fd, char *out, size_t outlen)
{
	struct drm_unique unique;
	char buf[DG_MAX_PATH];
	int rc;

	memset(&unique, 0, sizeof(unique));
	rc = dg_ops_call(fd, DRM_IOCTL_GET_UNIQUE, &unique);
	if (rc < 0)
		return (-1);
	if (unique.unique_len == 0 || unique.unique_len >= sizeof(buf))
		return (-1);
	memset(buf, 0, sizeof(buf));
	unique.unique = buf;
	unique.unique_len = sizeof(buf);
	rc = dg_ops_call(fd, DRM_IOCTL_GET_UNIQUE, &unique);
	if (rc < 0)
		return (-1);
	if (dg_busid_normalise(buf, out, outlen) != 0) {
		/* Keep the raw answer when it is not a pci: bus id. */
		snprintf(out, outlen, "%s", buf);
	}
	return (0);
}

int
dg_find_nodes(struct dg_ctx *ctx, struct dg_node_ref *out, int max)
{
	struct dg_node_ref refs[DG_MAX_NODES];
	char unique[DG_MAX_NAME];
	int n, found = 0, i;

	n = ctx->ops->scan(refs, DG_MAX_NODES);
	if (n < 0)
		return (-1);
	for (i = 0; i < n && found < max; i++) {
		int fd;

		fd = ctx->ops->open(refs[i].path);
		if (fd < 0)
			continue;
		if (node_unique(fd, unique, sizeof(unique)) == 0 &&
		    strcmp(unique, ctx->busid) == 0) {
			ctx->ops->stat_node(refs[i].path, &refs[i]);
			out[found++] = refs[i];
		}
		ctx->ops->close(fd);
	}
	return (found);
}

/* Whether PATH is /dev/dri/cardN or /dev/dri/renderDN, and nothing else. */
static int
is_dri_node_path(const char *path)
{
	static const char dir[] = "/dev/dri/";
	const char *base, *digits;

	if (strncmp(path, dir, sizeof(dir) - 1) != 0)
		return (0);
	base = path + sizeof(dir) - 1;
	if (strncmp(base, "card", 4) == 0)
		digits = base + 4;
	else if (strncmp(base, "renderD", 7) == 0)
		digits = base + 7;
	else
		return (0);
	return (*digits != '\0' && strspn(digits, "0123456789") == strlen(digits));
}

int
dg_node_from_path(const struct dg_ctx *ctx, const char *path,
    struct dg_node_ref *out)
{
	const char *base = strrchr(path, '/');

	memset(out, 0, sizeof(*out));
	if (!is_dri_node_path(path) || strlen(path) >= sizeof(out->path))
		return (-1);
	snprintf(out->path, sizeof(out->path), "%s", path);
	snprintf(out->name, sizeof(out->name), "%s",
	    base != NULL ? base + 1 : path);
	return (ctx->ops->stat_node(path, out));
}
