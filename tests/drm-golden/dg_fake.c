/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_fake.c - the scripted ioctl layer (Track #2381): the node table, the
 * script and seat state, the file-descriptor table and the core ioctls.
 */

#include "dg.h"
#include "dg_fake.h"
#include "nvidia-drm-ioctl.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fake_state fake;

/* The four nodes: two cards whose numbers are swapped against the bus order,
 * and the render node of each.  The NVIDIA card is card1 / renderD128. */
const struct fake_node fake_nodes[FAKE_NODES] = {
	{ "card0", "/dev/dri/card0", "pci:0000:02:00.0", "other-drm",
	  0, 5, 0660, 0, 0 },
	{ "card1", "/dev/dri/card1", "pci:0000:01:00.0", "nvidia-drm",
	  0, 5, 0660, 1, 0 },
	{ "renderD128", "/dev/dri/renderD128", "pci:0000:01:00.0",
	  "nvidia-drm", 0, 5, 0660, 1, 1 },
	{ "renderD129", "/dev/dri/renderD129", "pci:0000:02:00.0", "other-drm",
	  0, 5, 0660, 0, 1 },
};

static const uint64_t nvidia_caps[][2] = {
	{ DRM_CAP_DUMB_BUFFER, 1 },
	{ DRM_CAP_VBLANK_HIGH_CRTC, 0 },
	{ DRM_CAP_DUMB_PREFERRED_DEPTH, 32 },
	{ DRM_CAP_DUMB_PREFER_SHADOW, 0 },
	{ DRM_CAP_PRIME, 3 },
	{ DRM_CAP_TIMESTAMP_MONOTONIC, 1 },
	{ DRM_CAP_ASYNC_PAGE_FLIP, 1 },
	{ DRM_CAP_CURSOR_WIDTH, 256 },
	{ DRM_CAP_CURSOR_HEIGHT, 256 },
	{ DRM_CAP_ADDFB2_MODIFIERS, 1 },
	{ DRM_CAP_PAGE_FLIP_TARGET, 1 },
	{ DRM_CAP_CRTC_IN_VBLANK_EVENT, 1 },
	{ DRM_CAP_SYNCOBJ, 1 },
	{ DRM_CAP_SYNCOBJ_TIMELINE, 1 },
	{ DRM_CAP_ATOMIC_ASYNC_PAGE_FLIP, 1 },
};

const struct fake_node *
fake_node_by_path(const char *path)
{
	size_t i;

	for (i = 0; i < FAKE_NODES; i++)
		if (strcmp(fake_nodes[i].path, path) == 0)
			return (&fake_nodes[i]);
	return (NULL);
}

static int
node_index(const char *path)
{
	size_t i;

	for (i = 0; i < FAKE_NODES; i++)
		if (strcmp(fake_nodes[i].path, path) == 0)
			return ((int)i);
	return (-1);
}

static void
read_script(const char *path)
{
	FILE *in;
	char line[256];
	int i;

	in = fopen(path, "r");
	if (in == NULL)
		return;
	while (fgets(line, sizeof(line), in) != NULL) {
		line[strcspn(line, "\r\n")] = '\0';
		if (strncmp(line, "open-fail ", 10) == 0) {
			i = node_index(line + 10);
			if (i >= 0)
				fake.open_fail[i] = 1;
		} else if (strncmp(line, "open-fail-ungranted ", 20) == 0) {
			i = node_index(line + 20);
			if (i >= 0)
				fake.open_fail_ungranted[i] = 1;
		} else if (strncmp(line, "exit-child ", 11) == 0) {
			for (i = 0; i < DG_ID_COUNT; i++)
				if (strcmp(line + 11,
				    dg_identity_name((enum dg_identity)i)) == 0)
					fake.exit_identity = i;
		} else if (strncmp(line, "ioctl-fail ", 11) == 0) {
			fake.ioctl_fail = strtoul(line + 11, NULL, 0);
			fake.have_ioctl_fail = 1;
		} else if (strncmp(line, "extra-props ", 12) == 0) {
			fake.extra_props = atoi(line + 12);
			if (fake.extra_props < 0)
				fake.extra_props = 0;
			if (fake.extra_props > FAKE_EXTRA_MAX)
				fake.extra_props = FAKE_EXTRA_MAX;
		} else if (strncmp(line, "grow-counts", 11) == 0) {
			fake.grow_counts = 1;
		} else if (strncmp(line, "absurd-counts", 13) == 0) {
			fake.absurd_counts = 1;
		} else if (strncmp(line, "short-read", 10) == 0) {
			fake.short_read = 1;
		} else if (strncmp(line, "empty-unique", 12) == 0) {
			fake.empty_unique = 1;
		} else if (strncmp(line, "twin-cards", 10) == 0) {
			fake.twin_cards = 1;
		} else if (strncmp(line, "hide-twin", 9) == 0) {
			fake.hide_twin = 1;
		}
	}
	fclose(in);
}

static void
read_seat(const char *path)
{
	FILE *in;
	char word[32];

	in = fopen(path, "r");
	if (in == NULL)
		return;
	if (fscanf(in, "%31s", word) == 1 && strcmp(word, "granted") == 0)
		fake.seat_granted = 1;
	fclose(in);
}

void
fake_init(void)
{
	const char *script, *seat;

	if (fake.ready)
		return;
	memset(&fake, 0, sizeof(fake));
	fake.ready = 1;
	fake.exit_identity = -1;
	script = getenv("DRM_GOLDEN_FAKE_SCRIPT");
	if (script != NULL)
		read_script(script);
	seat = getenv("DRM_GOLDEN_FAKE_SEAT");
	if (seat != NULL)
		read_seat(seat);
}

static int
fake_scan(struct dg_node_ref *out, int max)
{
	int n = 0, i;

	for (i = 0; i < FAKE_NODES && n < max; i++) {
		snprintf(out[n].name, sizeof(out[n].name), "%s", fake_nodes[i].name);
		snprintf(out[n].path, sizeof(out[n].path), "%s", fake_nodes[i].path);
		out[n].uid = fake_nodes[i].uid;
		out[n].gid = fake_nodes[i].gid;
		out[n].mode = fake_nodes[i].mode;
		n++;
	}
	return (n);
}

static int
fake_stat(const char *path, struct dg_node_ref *out)
{
	const struct fake_node *node = fake_node_by_path(path);

	if (node == NULL)
		return (-1);
	out->uid = node->uid;
	out->gid = node->gid;
	out->mode = node->mode;
	return (0);
}

static int
fake_open(const char *path)
{
	const struct fake_node *node = fake_node_by_path(path);
	int i, slot;

	if (node == NULL) {
		errno = ENODEV;
		return (-1);
	}
	i = node_index(path);
	if (fake.exit_identity >= 0 && (int)dg_identity_now == fake.exit_identity)
		exit(FAKE_EXIT_STATUS);
	if (fake.open_fail[i] ||
	    (fake.open_fail_ungranted[i] && dg_identity_now == DG_ID_UNGRANTED)) {
		errno = EACCES;
		return (-1);
	}
	for (slot = 0; slot < FAKE_MAX_FDS; slot++)
		if (!fake.fd[slot].used)
			break;
	if (slot == FAKE_MAX_FDS) {
		errno = EMFILE;
		return (-1);
	}
	memset(&fake.fd[slot], 0, sizeof(fake.fd[slot]));
	fake.fd[slot].used = 1;
	fake.fd[slot].node = i;
	return (FAKE_FD_BASE + slot);
}

static int
fake_close(int fd)
{
	int slot = fd - FAKE_FD_BASE;

	if (slot < 0 || slot >= FAKE_MAX_FDS || !fake.fd[slot].used)
		return (-1);
	memset(&fake.fd[slot], 0, sizeof(fake.fd[slot]));
	return (0);
}

static long
fake_read(int fd, void *buf, size_t len)
{
	struct drm_event_vblank event;
	struct fake_fd *f;
	int slot = fd - FAKE_FD_BASE;

	if (slot < 0 || slot >= FAKE_MAX_FDS || !fake.fd[slot].used)
		return (-1);
	f = &fake.fd[slot];
	if (fake.short_read) {
		/* A short read hands back only the bytes it wrote. */
		size_t n = len < FAKE_SHORT_READ ? len : FAKE_SHORT_READ;

		memset(buf, 0, n);
		return ((long)n);
	}
	if (!f->pending_event)
		return (0);
	memset(&event, 0, sizeof(event));
	event.base.type = DRM_EVENT_FLIP_COMPLETE;
	event.base.length = sizeof(event);
	event.user_data = 0x2381u;
	event.sequence = 42;
	event.tv_sec = 1000;
	event.tv_usec = 2000;
	if (len < sizeof(event))
		return (-1);
	memcpy(buf, &event, sizeof(event));
	f->pending_event = 0;
	return ((long)sizeof(event));
}

static int
fake_poll(int fd, int timeout_ms)
{
	struct fake_fd *f;
	int slot = fd - FAKE_FD_BASE;

	(void)timeout_ms;
	if (slot < 0 || slot >= FAKE_MAX_FDS || !fake.fd[slot].used)
		return (-1);
	f = &fake.fd[slot];
	return (f->pending_event ? 1 : 0);
}

static void *
fake_mmap(void *addr, size_t len, int prot, int flags, int fd, uint64_t off)
{
	unsigned char *buf;

	(void)addr;
	(void)prot;
	(void)flags;
	(void)fd;
	(void)off;
	buf = calloc(1, len);
	return (buf);
}

static int
fake_munmap(void *addr, size_t len)
{
	(void)len;
	free(addr);
	return (0);
}

int
fake_gated(unsigned long req)
{
	return (req == DRM_IOCTL_MODE_PAGE_FLIP ||
	    req == DRM_IOCTL_NVIDIA_GET_CRTC_CRC32 ||
	    req == DRM_IOCTL_NVIDIA_GET_CRTC_CRC32_V2 ||
	    req == DRM_IOCTL_NVIDIA_GRANT_PERMISSIONS ||
	    req == DRM_IOCTL_NVIDIA_REVOKE_PERMISSIONS);
}

#define FAKE_MAGIC	0x1234

/* ---- the core ioctls --------------------------------------------------- */

/* Copy SRC into the caller's buffer DST of *LEN bytes; *LEN is the length. */
static void
fake_fill_string(char *dst, size_t *len, const char *src)
{
	if (dst != NULL && *len > 0) {
		strncpy(dst, src, *len - 1);
		dst[*len - 1] = '\0';
	}
	*len = strlen(src);
}

static int
fake_version(struct drm_version *v, const struct fake_node *node)
{
	v->version_major = 0;
	v->version_minor = 0;
	v->version_patchlevel = 0;
	fake_fill_string(v->name, &v->name_len, node->driver);
	fake_fill_string(v->date, &v->date_len, "20160202");
	fake_fill_string(v->desc, &v->desc_len, "NVIDIA DRM driver");
	return (0);
}

static int
fake_get_cap(struct drm_get_cap *c, const struct fake_node *node)
{
	uint64_t value = 0;
	size_t i;

	for (i = 0; i < sizeof(nvidia_caps) / sizeof(nvidia_caps[0]); i++)
		if (nvidia_caps[i][0] == c->capability) {
			value = node->nvidia ? nvidia_caps[i][1] :
			    (nvidia_caps[i][0] == DRM_CAP_DUMB_BUFFER ? 1 : 0);
			break;
		}
	c->value = value;
	return (0);
}

static int
fake_set_client_cap(struct drm_set_client_cap *c, struct fake_fd *f)
{
	if (c->capability < 1 || c->capability > FAKE_CAPS) {
		errno = EINVAL;
		return (-1);
	}
	f->caps[c->capability - 1] = (uint32_t)c->value;
	return (0);
}

static int
fake_auth(unsigned long req, struct drm_auth *a)
{
	if (req == DRM_IOCTL_GET_MAGIC) {
		a->magic = FAKE_MAGIC;
		return (0);
	}
	if (a->magic != FAKE_MAGIC) {
		errno = EINVAL;
		return (-1);
	}
	return (0);
}

int
fake_core(int fd, unsigned long req, void *arg)
{
	struct fake_fd *f = &fake.fd[fd - FAKE_FD_BASE];
	const struct fake_node *node = &fake_nodes[f->node];

	switch (req) {
	case DRM_IOCTL_VERSION:
		return (fake_version(arg, node));
	case DRM_IOCTL_GET_UNIQUE:
		return (fake_get_unique(arg, node));
	case DRM_IOCTL_GET_CAP:
		return (fake_get_cap(arg, node));
	case DRM_IOCTL_SET_CLIENT_CAP:
		return (fake_set_client_cap(arg, f));
	case DRM_IOCTL_GET_MAGIC:
	case DRM_IOCTL_AUTH_MAGIC:
		return (fake_auth(req, arg));
	case DRM_IOCTL_SET_MASTER:
	case DRM_IOCTL_DROP_MASTER:
		return (0);
	default:
		return (FAKE_NOT_MINE);
	}
}

static int
fake_fd_valid(int fd)
{
	int slot = fd - FAKE_FD_BASE;

	return (slot >= 0 && slot < FAKE_MAX_FDS && fake.fd[slot].used);
}

/* A render node answers the identity and device ioctls only. */
static int
fake_render(int fd, const struct fake_node *node, unsigned long req, void *arg)
{
	if (node->nvidia && (req == DRM_IOCTL_NVIDIA_GET_DEV_INFO ||
	    req == DRM_IOCTL_NVIDIA_GET_CLIENT_CAPABILITY ||
	    req == DRM_IOCTL_NVIDIA_GET_DRM_FILE_UNIQUE_ID))
		return (fake_nvidia(fd, req, arg));
	errno = EOPNOTSUPP;
	return (-1);
}

/* The seat gate: an ungranted identity, or a granted one without the seat. */
static int
fake_refused(unsigned long req)
{
	if (!fake_gated(req))
		return (0);
	return (dg_identity_now == DG_ID_UNGRANTED ||
	    (dg_identity_now == DG_ID_GRANTED && !fake.seat_granted));
}

int
fake_dispatch(int fd, unsigned long req, void *arg)
{
	const struct fake_node *node;
	int rc;

	fake_init();
	if (!fake_fd_valid(fd)) {
		errno = EBADF;
		return (-1);
	}
	node = &fake_nodes[fake.fd[fd - FAKE_FD_BASE].node];
	if (fake.have_ioctl_fail && req == fake.ioctl_fail) {
		errno = EIO;
		return (-1);
	}
	if (fake_refused(req)) {
		errno = EPERM;
		return (-1);
	}
	rc = fake_core(fd, req, arg);
	if (rc != FAKE_NOT_MINE)
		return (rc);
	if (node->render)
		return (fake_render(fd, node, req, arg));
	rc = fake_display(fd, req, arg);
	if (rc != FAKE_NOT_MINE)
		return (rc);
	rc = node->nvidia ? fake_nvidia(fd, req, arg) : FAKE_NOT_MINE;
	if (rc != FAKE_NOT_MINE)
		return (rc);
	rc = fake_legacy(req, arg);
	if (rc != FAKE_NOT_MINE)
		return (rc);
	errno = ENOTTY;
	return (-1);
}

const struct dg_ops dg_fake_ops = {
	.name = "fake",
	.fake = 1,
	.scan = fake_scan,
	.stat_node = fake_stat,
	.open = fake_open,
	.close = fake_close,
	.ioctl = fake_dispatch,
	.read = fake_read,
	.poll = fake_poll,
	.mmap = fake_mmap,
	.munmap = fake_munmap,
	.node_pci_id = fake_node_pci_id,
	.bus_pci_id = fake_bus_pci_id,
};

void
dg_backend_init(const struct dg_ops **ops, int fake_requested)
{
	if (!fake_requested) {
		fprintf(stderr, "drm-golden: the fake build needs --fake\n");
		exit(2);
	}
	fake_init();
	*ops = &dg_fake_ops;
}
