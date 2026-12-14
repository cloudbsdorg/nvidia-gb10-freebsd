/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_fake_display.c - the scripted KMS object graph (Track #2381): resources,
 * one crtc, one connector with an EDID, one encoder, two planes with an
 * IN_FORMATS blob, the properties those name, dumb buffers and one page flip.
 */

#include "dg.h"
#include "dg_fake.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>

#define FAKE_PITCH_ALIGN	64
#define FAKE_EDID_LEN		128
#define FAKE_MODE_WIDTH		1920
#define FAKE_MODE_HEIGHT	1080
#define FAKE_MAX_WIDTH		8192
#define FAKE_MAX_HEIGHT		4320
#define FAKE_GAMMA_SIZE		256
#define FAKE_MM_WIDTH		510
#define FAKE_MM_HEIGHT		290
#define FAKE_DPMS_OFF		3
#define FAKE_BPC_VALUE		8
#define FAKE_BPC_MAX		12
#define FAKE_FB_BASE		1000u

static const unsigned char in_formats[] = {
	/* header: version 1, flags 0, 2 formats at 24, 2 modifiers at 32 */
	0x01, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00,
	0x02, 0x00, 0x00, 0x00,
	0x18, 0x00, 0x00, 0x00,
	0x02, 0x00, 0x00, 0x00,
	0x20, 0x00, 0x00, 0x00,
	/* formats at 24: XRGB8888, ARGB8888 */
	0x58, 0x52, 0x32, 0x34,
	0x41, 0x52, 0x32, 0x34,
	/* modifier 0: LINEAR; each is the formats mask, offset, pad, modifier */
	0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	/* modifier 1: one non-linear */
	0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x01, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00,
};

static void
fill_edid(unsigned char *out)
{
	size_t i;

	for (i = 0; i < FAKE_EDID_LEN; i++)
		out[i] = (unsigned char)(i * 7 + 3);
}

static void
fill_mode(struct drm_mode_modeinfo *m)
{
	memset(m, 0, sizeof(*m));
	m->clock = 148500000;
	m->hdisplay = FAKE_MODE_WIDTH;
	m->hsync_start = 2008;
	m->hsync_end = 2052;
	m->htotal = 2200;
	m->vdisplay = FAKE_MODE_HEIGHT;
	m->vsync_start = 1084;
	m->vsync_end = 1089;
	m->vtotal = 1125;
	strncpy(m->name, "1920x1080", sizeof(m->name) - 1);
}

static uint64_t
align64(uint64_t x)
{
	return ((x + FAKE_PITCH_ALIGN - 1) & ~(uint64_t)(FAKE_PITCH_ALIGN - 1));
}

/* A property id and the value the connector (or plane) holds for it. */
struct fake_prop_value {
	uint32_t	id;
	uint64_t	value;
};

static const struct fake_prop_value connector_props[] = {
	{ FAKE_PROP_EDID, FAKE_BLOB_EDID },
	{ FAKE_PROP_DPMS, FAKE_DPMS_OFF },
	{ FAKE_PROP_MAX_BPC, FAKE_BPC_VALUE },
};

#define FAKE_N_CONNECTOR_PROPS \
	(sizeof(connector_props) / sizeof(connector_props[0]))

/* The definition of one property: its name, flags and value/enum counts. */
struct fake_prop_def {
	uint32_t	id;
	const char	*name;
	uint32_t	flags;
	uint32_t	count_values;
	uint32_t	count_enum_blobs;
	uint64_t	values[2];
};

static const struct fake_prop_def prop_defs[] = {
	{ FAKE_PROP_EDID, "EDID", DRM_MODE_PROP_BLOB | DRM_MODE_PROP_IMMUTABLE,
	    1, 0, { FAKE_BLOB_EDID, 0 } },
	{ FAKE_PROP_DPMS, "DPMS", DRM_MODE_PROP_ENUM, 1, 4,
	    { FAKE_DPMS_OFF, 0 } },
	{ FAKE_PROP_MAX_BPC, "max bpc",
	    DRM_MODE_PROP_RANGE | DRM_MODE_PROP_IMMUTABLE, 2, 0,
	    { FAKE_BPC_VALUE, FAKE_BPC_MAX } },
	{ FAKE_PROP_IN_FORMATS, "IN_FORMATS", DRM_MODE_PROP_BLOB, 1, 0,
	    { FAKE_BLOB_IN_FORMATS, 0 } },
	/* A legacy blob property: its enum area holds blob ids, not enums. */
	{ FAKE_PROP_LEGACY_BLOB, "legacy_blob", DRM_MODE_PROP_BLOB, 1, 1,
	    { FAKE_BLOB_EDID, 0 } },
};

static const char *const dpms_names[] = { "On", "Standby", "Suspend", "Off" };

#define FAKE_N_DPMS	4

static int
fake_invalid(void)
{
	errno = EINVAL;
	return (-1);
}

/*
 * The count-as-capacity protocol of the DRM list ioctls: the caller's count
 * is the room it offers, at most that many of the N entries of SRC are
 * copied to the user pointer PTR (when it is not 0), and the count the
 * caller reads back is always the real N.
 */
static void
fake_copy_out(uint64_t ptr, uint32_t room, const void *src, uint32_t n,
    size_t elem)
{
	if (ptr != 0)
		memcpy((void *)(uintptr_t)ptr, src, (room < n ? room : n) * elem);
}

static int
fake_resources(struct drm_mode_card_res *r)
{
	const uint32_t crtc = FAKE_CRTC_ID, conn = FAKE_CONNECTOR_ID;
	const uint32_t enc = FAKE_ENCODER_ID;

	fake_copy_out(r->crtc_id_ptr, r->count_crtcs, &crtc, 1, sizeof(crtc));
	fake_copy_out(r->connector_id_ptr, r->count_connectors, &conn, 1,
	    sizeof(conn));
	fake_copy_out(r->encoder_id_ptr, r->count_encoders, &enc, 1,
	    sizeof(enc));
	r->count_fbs = 0;
	r->count_crtcs = fake.absurd_counts ? FAKE_ABSURD_COUNT : 1;
	if (fake.grow_counts && r->crtc_id_ptr != 0)
		r->count_crtcs++;
	r->count_connectors = 1;
	r->count_encoders = 1;
	r->min_width = 1;
	r->max_width = FAKE_MAX_WIDTH;
	r->min_height = 1;
	r->max_height = FAKE_MAX_HEIGHT;
	return (0);
}

static int
fake_crtc(struct drm_mode_crtc *c)
{
	const uint32_t conn = FAKE_CONNECTOR_ID;

	if (c->crtc_id != FAKE_CRTC_ID)
		return (fake_invalid());
	fake_copy_out(c->set_connectors_ptr, c->count_connectors, &conn, 1,
	    sizeof(conn));
	c->fb_id = 0;
	c->x = 0;
	c->y = 0;
	c->gamma_size = FAKE_GAMMA_SIZE;
	c->mode_valid = 1;
	fill_mode(&c->mode);
	c->count_connectors = 1;
	return (0);
}

static int
fake_encoder(struct drm_mode_get_encoder *e)
{
	if (e->encoder_id != FAKE_ENCODER_ID)
		return (fake_invalid());
	e->encoder_type = DRM_MODE_ENCODER_TMDS;
	e->crtc_id = FAKE_CRTC_ID;
	e->possible_crtcs = 1;
	e->possible_clones = 0;
	return (0);
}

/* The properties of the connector: the fixed ones and the scripted extras. */
static uint32_t
fake_connector_prop_count(void)
{
	return ((uint32_t)FAKE_N_CONNECTOR_PROPS + (uint32_t)fake.extra_props);
}

/* The connector's property list as two arrays: ids (u32), values (u64). */
static void
fake_prop_arrays(uint32_t *pids, uint64_t *pvals)
{
	size_t i;

	for (i = 0; i < FAKE_N_CONNECTOR_PROPS; i++) {
		pids[i] = connector_props[i].id;
		pvals[i] = connector_props[i].value;
	}
	for (i = 0; i < (size_t)fake.extra_props; i++) {
		pids[FAKE_N_CONNECTOR_PROPS + i] = FAKE_PROP_EXTRA_BASE + (uint32_t)i;
		pvals[FAKE_N_CONNECTOR_PROPS + i] = i;
	}
}

/* Copy the connector property list out under the caller's room. */
static void
fake_copy_props(uint64_t ids_ptr, uint64_t values_ptr, uint32_t room)
{
	uint32_t pids[FAKE_N_CONNECTOR_PROPS + FAKE_EXTRA_MAX];
	uint64_t pvals[FAKE_N_CONNECTOR_PROPS + FAKE_EXTRA_MAX];

	fake_prop_arrays(pids, pvals);
	fake_copy_out(ids_ptr, room, pids, fake_connector_prop_count(),
	    sizeof(pids[0]));
	fake_copy_out(values_ptr, room, pvals, fake_connector_prop_count(),
	    sizeof(pvals[0]));
}

static int
fake_connector(struct drm_mode_get_connector *c)
{
	struct drm_mode_modeinfo mode;
	const uint32_t enc = FAKE_ENCODER_ID;

	if (c->connector_id != FAKE_CONNECTOR_ID)
		return (fake_invalid());
	fill_mode(&mode);
	fake_copy_out(c->modes_ptr, c->count_modes, &mode, 1, sizeof(mode));
	fake_copy_out(c->encoders_ptr, c->count_encoders, &enc, 1, sizeof(enc));
	fake_copy_props(c->props_ptr, c->prop_values_ptr, c->count_props);
	c->connector_type = DRM_MODE_CONNECTOR_HDMIA;
	c->connector_type_id = 1;
	c->encoder_id = FAKE_ENCODER_ID;
	c->connection = DRM_MODE_CONNECTED;
	c->mm_width = FAKE_MM_WIDTH;
	c->mm_height = FAKE_MM_HEIGHT;
	c->subpixel = 0;
	c->count_modes = 1;
	c->count_encoders = 1;
	c->count_props = fake_connector_prop_count();
	if (fake.grow_counts && c->props_ptr != 0)
		c->count_props++;
	return (0);
}

static void
fill_enums(struct drm_mode_property_enum *e)
{
	size_t i;

	memset(e, 0, sizeof(*e) * FAKE_N_DPMS);
	for (i = 0; i < FAKE_N_DPMS; i++) {
		e[i].value = i;
		strncpy(e[i].name, dpms_names[i], sizeof(e[i].name) - 1);
	}
}

/* The definition of a scripted extra property, which is a plain range. */
static int
fake_extra_def(uint32_t id, struct fake_prop_def *def)
{
	if (id < FAKE_PROP_EXTRA_BASE ||
	    id >= FAKE_PROP_EXTRA_BASE + (uint32_t)fake.extra_props)
		return (0);
	memset(def, 0, sizeof(*def));
	def->id = id;
	def->name = "extra";
	def->flags = DRM_MODE_PROP_RANGE;
	def->count_values = 1;
	def->values[0] = id - FAKE_PROP_EXTRA_BASE;
	return (1);
}

static const struct fake_prop_def *
fake_find_def(uint32_t id, struct fake_prop_def *extra)
{
	size_t i;

	for (i = 0; i < sizeof(prop_defs) / sizeof(prop_defs[0]); i++)
		if (prop_defs[i].id == id)
			return (&prop_defs[i]);
	return (fake_extra_def(id, extra) ? extra : NULL);
}

/* Copy the enum area of a property out: enum entries, or legacy blob ids. */
static void
fake_copy_enum_area(struct drm_mode_get_property *p,
    const struct fake_prop_def *def)
{
	struct drm_mode_property_enum enums[FAKE_N_DPMS];
	const uint32_t blob_ids[] = { FAKE_BLOB_EDID };

	if (def->count_enum_blobs == 0)
		return;
	if ((def->flags & DRM_MODE_PROP_ENUM) != 0) {
		fill_enums(enums);
		fake_copy_out(p->enum_blob_ptr, p->count_enum_blobs, enums,
		    def->count_enum_blobs, sizeof(enums[0]));
	} else
		fake_copy_out(p->enum_blob_ptr, p->count_enum_blobs, blob_ids,
		    def->count_enum_blobs, sizeof(blob_ids[0]));
}

static int
fake_property(struct drm_mode_get_property *p)
{
	struct fake_prop_def extra;
	const struct fake_prop_def *def = fake_find_def(p->prop_id, &extra);

	if (def == NULL)
		return (fake_invalid());
	fake_copy_out(p->values_ptr, p->count_values, def->values,
	    def->count_values, sizeof(def->values[0]));
	fake_copy_enum_area(p, def);
	memset(p->name, 0, sizeof(p->name));
	strncpy(p->name, def->name, sizeof(p->name) - 1);
	p->flags = def->flags;
	p->count_values = def->count_values;
	p->count_enum_blobs = def->count_enum_blobs;
	return (0);
}

static int
fake_blob(struct drm_mode_get_blob *b)
{
	const unsigned char *data;
	unsigned char edid_buf[FAKE_EDID_LEN];
	size_t len;

	if (b->blob_id == FAKE_BLOB_EDID) {
		fill_edid(edid_buf);
		data = edid_buf;
		len = FAKE_EDID_LEN;
	} else if (b->blob_id == FAKE_BLOB_IN_FORMATS) {
		data = in_formats;
		len = sizeof(in_formats);
	} else
		return (fake_invalid());
	fake_copy_out(b->data, b->length, data, (uint32_t)len, 1);
	b->length = (uint32_t)len;
	return (0);
}

static int
fake_plane_resources(struct drm_mode_get_plane_res *p)
{
	const uint32_t ids[] = { FAKE_PLANE_PRIMARY, FAKE_PLANE_CURSOR };

	fake_copy_out(p->plane_id_ptr, p->count_planes, ids, 2, sizeof(ids[0]));
	p->count_planes = 2;
	return (0);
}

static int
fake_plane(struct drm_mode_get_plane *p)
{
	const uint32_t both[] = { DRM_FORMAT_XRGB8888, DRM_FORMAT_ARGB8888 };
	int primary = p->plane_id == FAKE_PLANE_PRIMARY;
	uint32_t n = primary ? 2 : 1;

	if (!primary && p->plane_id != FAKE_PLANE_CURSOR)
		return (fake_invalid());
	fake_copy_out(p->format_type_ptr, p->count_format_types,
	    both + (primary ? 0 : 1), n, sizeof(both[0]));
	p->crtc_id = primary ? FAKE_CRTC_ID : 0;
	p->fb_id = 0;
	p->possible_crtcs = primary ? 1 : 0;
	p->gamma_size = 0;
	p->count_format_types = n;
	return (0);
}

static int
fake_object_properties(struct drm_mode_obj_get_properties *p)
{
	const uint32_t plane_id = FAKE_PROP_IN_FORMATS;
	const uint64_t plane_value = FAKE_BLOB_IN_FORMATS;
	const uint32_t legacy_id = FAKE_PROP_LEGACY_BLOB;
	const uint64_t legacy_value = FAKE_BLOB_EDID;

	if (p->obj_type == DRM_MODE_OBJECT_CONNECTOR &&
	    p->obj_id == FAKE_CONNECTOR_ID) {
		fake_copy_props(p->props_ptr, p->prop_values_ptr,
		    p->count_props);
		p->count_props = fake_connector_prop_count();
		return (0);
	}
	if (p->obj_type == DRM_MODE_OBJECT_PLANE &&
	    p->obj_id == FAKE_PLANE_PRIMARY) {
		fake_copy_out(p->props_ptr, p->count_props, &plane_id, 1,
		    sizeof(plane_id));
		fake_copy_out(p->prop_values_ptr, p->count_props, &plane_value,
		    1, sizeof(plane_value));
		p->count_props = 1;
		return (0);
	}
	if (p->obj_type == DRM_MODE_OBJECT_PLANE &&
	    p->obj_id == FAKE_PLANE_CURSOR) {
		fake_copy_out(p->props_ptr, p->count_props, &legacy_id, 1,
		    sizeof(legacy_id));
		fake_copy_out(p->prop_values_ptr, p->count_props, &legacy_value,
		    1, sizeof(legacy_value));
		p->count_props = 1;
		return (0);
	}
	if (p->obj_type == DRM_MODE_OBJECT_CRTC ||
	    p->obj_type == DRM_MODE_OBJECT_ENCODER) {
		p->count_props = 0;
		return (0);
	}
	return (fake_invalid());
}

static int
fake_create_dumb(struct fake_fd *f, struct drm_mode_create_dumb *d)
{
	f->dumb_handle = ++fake.next_handle;
	f->dumb_pitch = (uint32_t)align64((uint64_t)d->width * d->bpp / 8);
	f->dumb_size = (uint64_t)f->dumb_pitch * d->height;
	d->handle = f->dumb_handle;
	d->pitch = f->dumb_pitch;
	d->size = f->dumb_size;
	return (0);
}

static int
fake_map_dumb(struct drm_mode_map_dumb *m)
{
	if (m->handle == 0)
		return (fake_invalid());
	m->offset = FAKE_MAP_BASE + (uint64_t)m->handle * FAKE_MAP_STEP;
	return (0);
}

static int
fake_addfb2(struct fake_fd *f, struct drm_mode_fb_cmd2 *fb)
{
	if (fb->handles[0] == 0)
		return (fake_invalid());
	fb->fb_id = FAKE_FB_BASE + fb->handles[0];
	f->fb_id = fb->fb_id;
	return (0);
}

int
fake_display(int fd, unsigned long req, void *arg)
{
	struct fake_fd *f = &fake.fd[fd - FAKE_FD_BASE];

	switch (req) {
	case DRM_IOCTL_MODE_GETRESOURCES:
		return (fake_resources(arg));
	case DRM_IOCTL_MODE_GETCRTC:
		return (fake_crtc(arg));
	case DRM_IOCTL_MODE_GETENCODER:
		return (fake_encoder(arg));
	case DRM_IOCTL_MODE_GETCONNECTOR:
		return (fake_connector(arg));
	case DRM_IOCTL_MODE_GETPROPERTY:
		return (fake_property(arg));
	case DRM_IOCTL_MODE_GETPROPBLOB:
		return (fake_blob(arg));
	case DRM_IOCTL_MODE_GETPLANERESOURCES:
		return (fake_plane_resources(arg));
	case DRM_IOCTL_MODE_GETPLANE:
		return (fake_plane(arg));
	case DRM_IOCTL_MODE_OBJ_GETPROPERTIES:
		return (fake_object_properties(arg));
	case DRM_IOCTL_MODE_CREATE_DUMB:
		return (fake_create_dumb(f, arg));
	case DRM_IOCTL_MODE_MAP_DUMB:
		return (fake_map_dumb(arg));
	case DRM_IOCTL_MODE_ADDFB2:
		return (fake_addfb2(f, arg));
	case DRM_IOCTL_MODE_PAGE_FLIP:
		f->pending_event = 1;
		return (0);
	case DRM_IOCTL_MODE_DESTROY_DUMB:
	case DRM_IOCTL_MODE_RMFB:
		return (0);
	default:
		return (FAKE_NOT_MINE);
	}
}
