/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_node.c - find the NVIDIA card's /dev/dri nodes by PCI bus id, for
 * drm-golden(8) (Track #2381).  Never by number: every node the host has is
 * opened and asked GET_UNIQUE, and only the nodes whose unique is the bus id
 * asked for are recorded.  Two cards whose card numbers are swapped therefore
 * record the right one.
 *
 * The real nvidia-drm answers GET_UNIQUE with an empty string.  A node that
 * does is tied to its card by the PCI id (vendor:device) the host exposes for
 * it, compared with the PCI id of the device at the bus id.  When several
 * cards share that id the id cannot tell them apart: the lookup refuses, it
 * never guesses.
 */

#include "dg.h"

#include <errno.h>
#include <string.h>
#include <strings.h>

/* How a node answered GET_UNIQUE. */
enum unique_answer {
	UNIQUE_FAILED = -1,
	UNIQUE_TEXT = 0,
	UNIQUE_EMPTY = 1
};

static enum unique_answer
node_unique(int fd, char *out, size_t outlen)
{
	struct drm_unique unique;
	char buf[DG_MAX_PATH];
	int rc;

	memset(&unique, 0, sizeof(unique));
	rc = dg_ops_call(fd, DRM_IOCTL_GET_UNIQUE, &unique);
	if (rc < 0)
		return (UNIQUE_FAILED);
	if (unique.unique_len == 0) {
		out[0] = '\0';
		return (UNIQUE_EMPTY);
	}
	if (unique.unique_len >= sizeof(buf))
		return (UNIQUE_FAILED);
	memset(buf, 0, sizeof(buf));
	unique.unique = buf;
	unique.unique_len = sizeof(buf);
	rc = dg_ops_call(fd, DRM_IOCTL_GET_UNIQUE, &unique);
	if (rc < 0)
		return (UNIQUE_FAILED);
	if (dg_busid_normalise(buf, out, outlen) != 0) {
		/* Keep the raw answer when it is not a pci: bus id. */
		snprintf(out, outlen, "%s", buf);
	}
	return (UNIQUE_TEXT);
}

/* One more node's reading, kept for the message of a refusal. */
static void
seen_add(char *seen, size_t len, const char *name, const char *unique,
    const char *pci)
{
	size_t used = strlen(seen);

	if (used >= len)
		return;
	if (unique == NULL)	/* a status, not an answer: pci holds the words */
		snprintf(seen + used, len - used, "%s%s %s",
		    used > 0 ? "; " : "", name, pci);
	else
		snprintf(seen + used, len - used, "%s%s unique='%s' pci=%s",
		    used > 0 ? "; " : "", name, unique, pci);
}

/* What the lookup needs of the host to match a node by its PCI id. */
struct pci_want {
	int	known;			/* the bus id names a device */
	char	id[DG_MAX_NAME];	/* its vendor:device */
	int	same;			/* how many devices have that id */
};

static void
pci_want_read(const struct dg_ctx *ctx, struct pci_want *want)
{
	memset(want, 0, sizeof(*want));
	if (ctx->ops->bus_pci_id != NULL &&
	    ctx->ops->bus_pci_id(ctx->busid, want->id, sizeof(want->id),
	    &want->same) == 0)
		want->known = 1;
}

/* The PCI id of the node PATH as the host exposes it, "?" when it does not. */
static const char *
node_pci(const struct dg_ctx *ctx, const char *path, char *buf, size_t len)
{
	if (ctx->ops->node_pci_id == NULL ||
	    ctx->ops->node_pci_id(path, buf, len) != 0)
		snprintf(buf, len, "?");
	return (buf);
}

int
dg_find_nodes(struct dg_ctx *ctx, struct dg_node_ref *out, int max)
{
	struct dg_node_ref refs[DG_MAX_NODES];
	char unique[DG_MAX_NAME], pci[DG_MAX_NAME], seen[DG_MAX_MESSAGE];
	struct pci_want want;
	int n, found = 0, ambiguous = 0, i;

	ctx->failure[0] = '\0';
	seen[0] = '\0';
	n = ctx->ops->scan(refs, DG_MAX_NODES);
	if (n < 0) {
		snprintf(ctx->failure, sizeof(ctx->failure),
		    "cannot read /dev/dri for bus id %s", ctx->busid);
		return (-1);
	}
	pci_want_read(ctx, &want);
	for (i = 0; i < n && found < max; i++) {
		enum unique_answer answer;
		int fd, match = 0;

		fd = ctx->ops->open(refs[i].path);
		if (fd < 0) {
			seen_add(seen, sizeof(seen), refs[i].name, NULL, "open failed");
			continue;
		}
		answer = node_unique(fd, unique, sizeof(unique));
		pci[0] = '\0';
		if (answer == UNIQUE_TEXT) {
			match = strcmp(unique, ctx->busid) == 0;
		} else if (answer == UNIQUE_EMPTY) {
			node_pci(ctx, refs[i].path, pci, sizeof(pci));
			match = want.known && strcasecmp(pci, want.id) == 0;
			if (match && want.same > 1)
				ambiguous = 1;
		}
		if (answer == UNIQUE_FAILED)
			seen_add(seen, sizeof(seen), refs[i].name, NULL,
			    "GET_UNIQUE failed");
		else
			seen_add(seen, sizeof(seen), refs[i].name, unique,
			    pci[0] != '\0' ? pci : "-");
		if (match && !ambiguous) {
			ctx->ops->stat_node(refs[i].path, &refs[i]);
			out[found++] = refs[i];
		}
		ctx->ops->close(fd);
	}
	if (ambiguous) {
		snprintf(ctx->failure, sizeof(ctx->failure),
		    "bus id %s: GET_UNIQUE answers empty and %d cards share PCI "
		    "id %s, so the nodes cannot be told apart (read: %s). Run with only one of "
		    "these cards present.",
		    ctx->busid, want.same, want.id, seen);
		return (-1);
	}
	if (found == 0)
		snprintf(ctx->failure, sizeof(ctx->failure),
		    "no /dev/dri node answers bus id %s (%s; read: %s). Check the bus id "
		    "against pciconf -lv (dddd:bb:ss.f).",
		    ctx->busid, want.known ? want.id : "no display device at "
		    "that bus id", seen);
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
