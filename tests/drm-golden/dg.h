/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg.h - the shared types of drm-golden(8) (Track #2381).
 *
 * drm-golden records what today's nvidia-drm answers, as golden fixtures every
 * later phase of the native module must match.  The tool talks to the device
 * nodes through one ops table: dg_syscalls.c is the real host, dg_fake.c is a
 * scripted layer the tests drive (a compile-time seam, not LD_PRELOAD; see
 * tests/drm-golden/README.md).  Everything else - discovery, recording,
 * identity runs, compare - is the same code for both.
 */

#ifndef DG_H
#define DG_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "dg_json.h"
#include "dg_drm.h"

#define DG_SCHEMA		"drm-golden-2"
#define DG_VERSION_STRING	"1.0.0"
#define DG_VERSION_MAJOR	1
#define DG_VERSION_MINOR	0
#define DG_VERSION_PATCH	0

#define DG_COUNT_LIMIT		65536u	/* the most entries one list may name */
#define DG_BLOB_LIMIT		(1u << 20)	/* the longest blob read */
#define DG_MAX_NODES		16
#define DG_MAX_NAME		32
#define DG_MAX_PATH		128
#define DG_READBACK_BYTES	16
#define DG_DUMB_SIZES		4
#define DG_MAX_EVENTS		4
#define DG_MAX_CHILDREN		3
#define DG_MAX_MESSAGE		512

/* The three identities of a phase-0 run. */
enum dg_identity {
	DG_ID_UNGRANTED = 0,
	DG_ID_GRANTED,
	DG_ID_ROOT,
	DG_ID_COUNT
};

/* A /dev/dri node as the host sees it. */
struct dg_node_ref {
	char		name[DG_MAX_NAME];
	char		path[DG_MAX_PATH];
	unsigned	uid;
	unsigned	gid;
	unsigned	mode;
};

/* What one recording of one node by one identity learns about the graph. */
struct dg_graph_ids {
	int		have_crtc;
	uint32_t	crtc_id;
	int		have_connector;
	uint32_t	connector_id;
	uint32_t	dpy_id;
	int		have_fb;
	uint32_t	fb_id;
};

struct dg_ctx {
	const struct dg_ops	*ops;
	const char		*busid;		/* normalised dddd:bb:ss.f */
	enum dg_identity	identity;
	int			modeset;	/* hw.nvidiadrm.modeset, or --modeset */
	/* The nodes of the bus id, found once by the recording process and
	 * handed to every identity run, so a node an identity cannot open is
	 * recorded as open-failed and not lost. */
	struct dg_node_ref	nodes[DG_MAX_NODES];
	int			nnodes;
	/* Why a recording failed, for the message; empty when it did not. */
	char			failure[DG_MAX_MESSAGE];
};

/* The blobs one recording reads; each is fetched once and shared. */
struct dg_blobset {
	int		n;
	int		cap;
	uint32_t	*id;
	uint32_t	*len;
	unsigned char	**data;
};

/*
 * Counted lists.  A DRM list ioctl is asked twice: the first pass learns the
 * counts, the second fills arrays sized from them.  dg_counted() allocates
 * such an array, or refuses (NULL, dg_refused set, a message on stderr) when
 * the driver names an absurd count, so a recording never truncates silently
 * and never allocates without bound.
 */
extern int dg_refused;
void *dg_counted(uint32_t count, size_t elem, const char *what);
void dg_refuse(const char *what, uint32_t count, uint32_t limit);
void dg_changed(const char *what, uint32_t first, uint32_t second);
void dg_out_of_memory(const char *what);

/* A growing set of ids, for the properties a recording must describe. */
struct dg_idset {
	uint32_t	*v;
	uint32_t	n;
	uint32_t	cap;
};

int dg_idset_add(struct dg_idset *set, uint32_t id);
void dg_idset_free(struct dg_idset *set);
void dg_blobset_free(struct dg_blobset *bs);

int dg_blob_fetch(struct dg_blobset *bs, int fd, uint32_t blob_id);
struct djv *dg_entry_props(const struct djv *entry);
int dg_property_blob(int fd, const struct djv *entry, const char *name,
    uint32_t *blob_id);
struct djv *dg_blob_json(const struct dg_blobset *bs, uint32_t blob_id);
struct djv *dg_blobs_json(const struct dg_blobset *bs);

struct dg_ops {
	const char	*name;
	int		fake;
	/* Fill out[] with the DRM nodes this host has; returns the count. */
	int		(*scan)(struct dg_node_ref *out, int max);
	/* Fill owner, group and mode of one path. */
	int		(*stat_node)(const char *path, struct dg_node_ref *out);
	int		(*open)(const char *path);
	int		(*close)(int fd);
	int		(*ioctl)(int fd, unsigned long req, void *arg);
	long		(*read)(int fd, void *buf, size_t len);
	int		(*poll)(int fd, int timeout_ms);
	void		*(*mmap)(void *addr, size_t len, int prot, int flags,
			    int fd, uint64_t off);
	int		(*munmap)(void *addr, size_t len);
	/* The PCI id ("vendor:device", hex) the host says the node PATH is, for a
	 * driver whose GET_UNIQUE answers nothing; 0, or -1 when it is not known. */
	int		(*node_pci_id)(const char *path, char *out, size_t outlen);
	/* The PCI id of the display device at BUSID (dddd:bb:ss.f) and in *SAME how
	 * many display devices have that id; 0, or -1 when none is at BUSID. */
	int		(*bus_pci_id)(const char *busid, char *out, size_t outlen,
			    int *same);
};

extern const struct dg_ops dg_syscalls_ops;
extern const struct dg_ops dg_fake_ops;

/* Pick the backend at link time: the shipped tool links dg_syscalls.c, the
 * test build links dg_fake.c.  fake != 0 asks for the scripted layer; the
 * shipped tool refuses it (it has none). */
void dg_backend_init(const struct dg_ops **ops, int fake);

/* The identity the current process records (set from --identity). */
extern enum dg_identity dg_identity_now;

/* --modeset N, or -1 to read hw.nvidiadrm.modeset. */
extern int dg_modeset_override;
int dg_modeset_knob(void);

/* The ops table in force for this process (set once by main). */
extern const struct dg_ops *dg_ops_now;

static inline int
dg_ops_call(int fd, unsigned long req, void *arg)
{
	return (dg_ops_now->ioctl(fd, req, arg));
}

/* ---- names and small helpers (dg_util.c) ------------------------------ */

const char *dg_identity_name(enum dg_identity id);
const char *dg_errno_name(int errnum);
const char *dg_cap_name(uint64_t cap);
const char *dg_client_cap_name(uint64_t cap);
const char *dg_prop_type_name(uint32_t flags);
const char *dg_connector_type_name(uint32_t type);
const char *dg_encoder_type_name(uint32_t type);
const char *dg_connection_name(uint32_t connection);
const char *dg_event_type_name(uint32_t type);
const char *dg_format_name(uint32_t fourcc);
int dg_busid_normalise(const char *in, char *out, size_t outlen);
int dg_pci_location_parse(const char *location, unsigned *domain,
    unsigned *bus, unsigned *slot, unsigned *func);
int dg_pnp_field(const char *pnp, const char *name, unsigned *value);
uint32_t dg_fnv1a32(const unsigned char *data, size_t len);
void dg_hex(const unsigned char *data, size_t len, char *out, size_t outlen);

/* The path of this executable, for re-execing one identity (set by main). */
extern const char *dg_prog;

/* Fill out[] with the nodes whose GET_UNIQUE is ctx->busid; returns the count,
 * -1 when /dev/dri cannot be read. */
int dg_find_nodes(struct dg_ctx *ctx, struct dg_node_ref *out, int max);

/* The node ref of one known path (name from the path, owner/group/mode from
 * the host); 0, or -1 when the path is not a /dev/dri node. */
int dg_node_from_path(const struct dg_ctx *ctx, const char *path,
    struct dg_node_ref *out);

/* ---- recording (dg_record.c and its concern files) -------------------- */

struct djv *dg_record_identity(struct dg_ctx *ctx,
    const struct dg_node_ref *node, unsigned uid, int granted);
struct djv *dg_record_version(int fd, int *rc, int *errnum);
struct djv *dg_record_unique(int fd, int *rc, int *errnum);
struct djv *dg_record_caps(int fd);
struct djv *dg_record_client_caps(int fd);
struct djv *dg_record_graph(int fd, struct dg_graph_ids *ids);
struct djv *dg_record_properties(int fd, struct dg_blobset *bs,
    const struct dg_idset *ids);
void dg_record_in_formats(int fd, struct dg_blobset *bs, struct djv *planes);
struct djv *dg_record_dumb(int fd);
struct djv *dg_record_nvidia(int fd, const struct dg_graph_ids *ids, int modeset);
struct djv *dg_record_legacy(int fd);
struct djv *dg_record_flip(int fd, struct dg_graph_ids *ids);

/* ---- the document and the identity runs ------------------------------- */

struct djv *dg_record_child(struct dg_ctx *ctx, unsigned uid, int granted,
    int jsonl);
unsigned dg_identity_uid(enum dg_identity id, unsigned user_uid);
struct djv *dg_record_document(struct dg_ctx *ctx, const char *user,
    const char *seat_tool, int jsonl, int *status);
void dg_document_to_jsonl(const struct djv *document, FILE *out);

#endif /* DG_H */
