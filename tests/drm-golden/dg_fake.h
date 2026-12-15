/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_fake.h - the scripted ioctl layer drm-golden(8) is tested against
 * (Track #2381).  It is a compile-time seam, not LD_PRELOAD: the tests link
 * dg_fake.c into a second binary from the same sources, so the real recorder,
 * the real document builder and the real compare all run unchanged and only
 * the device answers are scripted.  The script and the seat state come from
 * the environment:
 *
 *   DRM_GOLDEN_FAKE_SCRIPT  a file of directives, one per line:
 *       open-fail PATH            every open of PATH fails EACCES
 *       open-fail-ungranted PATH  an open of PATH by the ungranted identity
 *                                 fails EACCES (a node it may not open)
 *       exit-child IDENTITY       the child run of that identity exits 3 at
 *                                 its first open (a failed identity run)
 *       extra-props N             the connector has N more properties
 *       absurd-counts             GETRESOURCES names an absurd CRTC count
 *       grow-counts               a list names one more entry on its fetch
 *                                 pass than on its query pass
 *       ioctl-fail HEX            that request code fails EIO
 *       short-read                an event read returns fewer bytes
 *       empty-unique              GET_UNIQUE answers length 0, as the real
 *                                 nvidia-drm does; a node is then tied to its
 *                                 card by its PCI id
 *       hide-twin                 with twin-cards, the host reports only one
 *                                 device of the id, so only the nodes show it
 *       twin-cards                both cards have the same PCI id, so the id
 *                                 alone cannot tell them apart
 *   DRM_GOLDEN_FAKE_SEAT    a file whose contents are "granted" or "revoked"
 *
 * The fake answers a small, fixed object graph: one crtc, one connector
 * (HDMI-A, connected, one mode, an EDID blob), one encoder, two planes (a
 * primary with an IN_FORMATS blob and a cursor), the properties those name,
 * dumb buffers with a 64-byte pitch alignment, and the 24 DRM_NVIDIA_* probes
 * the recorder issues.
 */

#ifndef DG_FAKE_H
#define DG_FAKE_H

#include <stddef.h>
#include <stdint.h>

#include "dg.h"

#define FAKE_MAX_FDS		16
#define FAKE_NODES		4
#define FAKE_CAPS		8
#define FAKE_FD_BASE		100
#define FAKE_EXIT_STATUS	3	/* the status of an exit-child run */
#define FAKE_SHORT_READ		4	/* bytes a short read returns */

/* The ids of the scripted object graph. */
#define FAKE_CRTC_ID            1
#define FAKE_CONNECTOR_ID       1
#define FAKE_ENCODER_ID         1
#define FAKE_PLANE_PRIMARY      2
#define FAKE_PLANE_CURSOR       3
#define FAKE_PROP_EDID          10
#define FAKE_PROP_DPMS          11
#define FAKE_PROP_MAX_BPC       12
#define FAKE_PROP_IN_FORMATS    13
#define FAKE_BLOB_EDID          100
#define FAKE_BLOB_IN_FORMATS    101
#define FAKE_PROP_LEGACY_BLOB   14
#define FAKE_PROP_EXTRA_BASE    1000
#define FAKE_EXTRA_MAX          256
#define FAKE_ABSURD_COUNT       0x7fffffffu
#define FAKE_MAP_BASE           0x100000u
#define FAKE_MAP_STEP           0x1000u

struct fake_node {
	const char	*name;
	const char	*path;
	const char	*unique;
	const char	*driver;
	unsigned	uid;
	unsigned	gid;
	unsigned	mode;
	int		nvidia;		/* the card the bus id names */
	int		render;		/* a render node: no display */
};

struct fake_fd {
	int		used;
	int		node;
	int		pending_event;
	uint32_t	caps[FAKE_CAPS];
	uint32_t	dumb_handle;
	uint32_t	dumb_pitch;
	uint64_t	dumb_size;
	uint32_t	fb_id;
};

struct fake_state {
	int		ready;
	struct fake_fd	fd[FAKE_MAX_FDS];
	int		open_fail[FAKE_NODES];
	int		open_fail_ungranted[FAKE_NODES];
	int		exit_identity;	/* -1, or the identity that exits */
	int		short_read;
	int		empty_unique;	/* GET_UNIQUE answers an empty string */
	int		hide_twin;	/* the host count misses the twin */
	int		twin_cards;	/* both cards are the same vendor:device */
	int		extra_props;
	int		absurd_counts;
	int		grow_counts;
	int		have_ioctl_fail;
	unsigned long	ioctl_fail;
	int		seat_granted;
	uint32_t	next_handle;
	uint32_t	next_fb;
};

extern struct fake_state fake;
extern const struct fake_node fake_nodes[FAKE_NODES];
const struct fake_node *fake_node_by_path(const char *path);

/* dg_fake_pci.c: GET_UNIQUE and the PCI facts the host exposes about a node. */
int fake_get_unique(struct drm_unique *u, const struct fake_node *node);
int fake_node_pci_id(const char *path, char *out, size_t outlen);
int fake_bus_pci_id(const char *busid, char *out, size_t outlen, int *same);

void fake_init(void);
int fake_dispatch(int fd, unsigned long req, void *arg);
/* A layer that does not own a request returns FAKE_NOT_MINE; 0 and -1 (with
 * errno) are answers, so a refusal is never mistaken for "not handled". */
#define FAKE_NOT_MINE		(-2)

int fake_core(int fd, unsigned long req, void *arg);
int fake_display(int fd, unsigned long req, void *arg);
int fake_nvidia(int fd, unsigned long req, void *arg);
int fake_legacy(unsigned long req, void *arg);
/* 1 when the seat gate refuses this command for an ungranted file. */
int fake_gated(unsigned long req);

#endif /* DG_FAKE_H */
