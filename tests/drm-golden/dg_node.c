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
	UNIQUE_EMPTY = 1,
	UNIQUE_UNSUPPORTED = 2	/* a render node refuses GET_UNIQUE (EACCES) */
};

#define NAME_CARD	"card"
#define NAME_RENDER	"renderD"

static int
name_is(const struct dg_node_ref *ref, const char *prefix)
{
	return (strncmp(ref->name, prefix, strlen(prefix)) == 0);
}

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

/* What one lookup learns as it reads the nodes. */
struct lookup {
	struct pci_want	want;
	int		cards;		/* card nodes matched by PCI id */
	int		ambiguous;
	char		seen[DG_MAX_MESSAGE];
};

/* Whether the opened node REF is the card of the bus id; records what it read. */
static int
node_matches(const struct dg_ctx *ctx, const struct dg_node_ref *ref, int fd,
    struct lookup *lk)
{
	char unique[DG_MAX_NAME], pci[DG_MAX_NAME];
	enum unique_answer answer;
	int match = 0;

	answer = node_unique(fd, unique, sizeof(unique));
	/* A render node refuses GET_UNIQUE; that is its nature, not a fault. */
	if (answer == UNIQUE_FAILED && name_is(ref, NAME_RENDER))
		answer = UNIQUE_UNSUPPORTED;
	pci[0] = '\0';
	if (answer == UNIQUE_TEXT) {
		match = strcmp(unique, ctx->busid) == 0;
	} else if (answer != UNIQUE_FAILED) {
		/* Empty, or no such ioctl (a render node): the PCI id. */
		node_pci(ctx, ref->path, pci, sizeof(pci));
		match = lk->want.known && strcasecmp(pci, lk->want.id) == 0;
		/* The host count may miss a twin: two card nodes that match by
		 * id are ambiguous whatever it says. */
		if (match && name_is(ref, NAME_CARD) &&
		    ++lk->cards > lk->want.same)
			lk->want.same = lk->cards;
		if (match && lk->want.same > 1)
			lk->ambiguous = 1;
	}
	if (answer == UNIQUE_FAILED || answer == UNIQUE_UNSUPPORTED) {
		char status[DG_MAX_NAME * 2];

		snprintf(status, sizeof(status), "GET_UNIQUE failed pci=%s", pci);
		seen_add(lk->seen, sizeof(lk->seen), ref->name, NULL, status);
	} else {
		seen_add(lk->seen, sizeof(lk->seen), ref->name, unique,
		    pci[0] != '\0' ? pci : "-");
	}
	return (match);
}

int
dg_find_nodes(struct dg_ctx *ctx, struct dg_node_ref *out, int max)
{
	struct dg_node_ref refs[DG_MAX_NODES];
	struct lookup lk;
	int n, found = 0, i;

	ctx->failure[0] = '\0';
	memset(&lk, 0, sizeof(lk));
	n = ctx->ops->scan(refs, DG_MAX_NODES);
	if (n < 0) {
		snprintf(ctx->failure, sizeof(ctx->failure),
		    "cannot read /dev/dri for bus id %s", ctx->busid);
		return (-1);
	}
	pci_want_read(ctx, &lk.want);
	for (i = 0; i < n && found < max; i++) {
		int fd = ctx->ops->open(refs[i].path);

		if (fd < 0) {
			seen_add(lk.seen, sizeof(lk.seen), refs[i].name, NULL,
			    "open failed");
			continue;
		}
		if (node_matches(ctx, &refs[i], fd, &lk) && !lk.ambiguous) {
			ctx->ops->stat_node(refs[i].path, &refs[i]);
			out[found++] = refs[i];
		}
		ctx->ops->close(fd);
	}
	if (lk.ambiguous) {
		found = 0;
		snprintf(ctx->failure, sizeof(ctx->failure),
		    "bus id %s: GET_UNIQUE gives no bus id and %d cards share PCI "
		    "id %s, so the nodes cannot be told apart (read: %s). Run with only one of "
		    "these cards present.",
		    ctx->busid, lk.want.same, lk.want.id, lk.seen);
		return (-1);
	}
	if (found == 0)
		snprintf(ctx->failure, sizeof(ctx->failure),
		    "no /dev/dri node answers bus id %s (%s; read: %s). Check the bus id "
		    "against pciconf -lv (dddd:bb:ss.f).",
		    ctx->busid, lk.want.known ? lk.want.id : "no display "
		    "device at that bus id", lk.seen);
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
