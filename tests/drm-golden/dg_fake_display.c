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
#include <string.h>

#define FAKE_PITCH_ALIGN	64
#define FAKE_CRTC_ID		1
#define FAKE_CONNECTOR_ID	1
#define FAKE_ENCODER_ID		1
#define FAKE_PLANE_PRIMARY	2
#define FAKE_PLANE_CURSOR	3
#define FAKE_PROP_EDID		10
#define FAKE_PROP_DPMS		11
#define FAKE_PROP_MAX_BPC	12
#define FAKE_PROP_IN_FORMATS	13
#define FAKE_BLOB_EDID		100
#define FAKE_BLOB_IN_FORMATS	101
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
#define FAKE_MAP_BASE		0x100000u
#define FAKE_MAP_STEP		0x1000u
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
	/* modifier 0: LINEAR */
	0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	/* modifier 1: one non-linear */
	0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00,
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
};

static const char *const dpms_names[] = { "On", "Standby", "Suspend", "Off" };

static int
fake_invalid(void)
{
	errno = EINVAL;
	return (-1);
}

static int
fake_resources(struct drm_mode_card_res *r)
{
	r->count_fbs = 0;
	r->count_crtcs = 1;
	r->count_connectors = 1;
	r->count_encoders = 1;
	r->min_width = 1;
	r->max_width = FAKE_MAX_WIDTH;
	r->min_height = 1;
	r->max_height = FAKE_MAX_HEIGHT;
	if (r->crtc_id_ptr != 0)
		*(uint32_t *)r->crtc_id_ptr = FAKE_CRTC_ID;
	if (r->connector_id_ptr != 0)
		*(uint32_t *)r->connector_id_ptr = FAKE_CONNECTOR_ID;
	if (r->encoder_id_ptr != 0)
		*(uint32_t *)r->encoder_id_ptr = FAKE_ENCODER_ID;
	return (0);
}

static int
fake_crtc(struct drm_mode_crtc *c)
{
	if (c->crtc_id != FAKE_CRTC_ID)
		return (fake_invalid());
	c->fb_id = 0;
	c->x = 0;
	c->y = 0;
	c->gamma_size = FAKE_GAMMA_SIZE;
	c->mode_valid = 1;
	fill_mode(&c->mode);
	c->count_connectors = 1;
	if (c->set_connectors_ptr != 0)
		*(uint32_t *)c->set_connectors_ptr = FAKE_CONNECTOR_ID;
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

/* Write the connector's property list at PIDS and PVALS. */
static void
fill_prop_values(uint32_t *pids, uint64_t *pvals)
{
	size_t i;

	for (i = 0; i < FAKE_N_CONNECTOR_PROPS; i++) {
		pids[i] = connector_props[i].id;
		pvals[i] = connector_props[i].value;
	}
}

static int
fake_connector(struct drm_mode_get_connector *c)
{
	if (c->connector_id != FAKE_CONNECTOR_ID)
		return (fake_invalid());
	c->connector_type = DRM_MODE_CONNECTOR_HDMIA;
	c->connector_type_id = 1;
	c->encoder_id = FAKE_ENCODER_ID;
	c->connection = DRM_MODE_CONNECTED;
	c->mm_width = FAKE_MM_WIDTH;
	c->mm_height = FAKE_MM_HEIGHT;
	c->subpixel = 0;
	if (c->modes_ptr != 0 && c->count_modes > 0) {
		fill_mode((struct drm_mode_modeinfo *)c->modes_ptr);
		c->count_modes = 1;
	}
	c->count_props = 0;
	c->count_encoders = 0;
	if (c->props_ptr == 0)
		return (0);
	fill_prop_values((uint32_t *)c->props_ptr,
	    (uint64_t *)c->prop_values_ptr);
	*(uint32_t *)c->encoders_ptr = FAKE_ENCODER_ID;
	c->count_props = FAKE_N_CONNECTOR_PROPS;
	c->count_encoders = 1;
	return (0);
}

static void
fill_enums(struct drm_mode_property_enum *e)
{
	size_t i;

	for (i = 0; i < sizeof(dpms_names) / sizeof(dpms_names[0]); i++) {
		e[i].value = i;
		strncpy(e[i].name, dpms_names[i], sizeof(e[i].name) - 1);
	}
}

static int
fake_property(struct drm_mode_get_property *p)
{
	const struct fake_prop_def *def = NULL;
	size_t i;

	for (i = 0; i < sizeof(prop_defs) / sizeof(prop_defs[0]); i++)
		if (prop_defs[i].id == p->prop_id)
			def = &prop_defs[i];
	if (def == NULL)
		return (fake_invalid());
	strncpy(p->name, def->name, sizeof(p->name) - 1);
	p->flags = def->flags;
	p->count_values = def->count_values;
	p->count_enum_blobs = def->count_enum_blobs;
	if (p->values_ptr != 0)
		memcpy((void *)p->values_ptr, def->values,
		    sizeof(def->values));
	if (p->enum_blob_ptr != 0 && p->prop_id == FAKE_PROP_DPMS)
		fill_enums((struct drm_mode_property_enum *)p->enum_blob_ptr);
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
	if (b->data != 0)
		memcpy((void *)b->data, data, len);
	b->length = len;
	return (0);
}

static int
fake_plane_resources(struct drm_mode_get_plane_res *p)
{
	uint32_t *ids;

	p->count_planes = 2;
	if (p->plane_id_ptr != 0) {
		ids = (uint32_t *)p->plane_id_ptr;
		ids[0] = FAKE_PLANE_PRIMARY;
		ids[1] = FAKE_PLANE_CURSOR;
	}
	return (0);
}

static int
fake_plane(struct drm_mode_get_plane *p)
{
	uint32_t *formats = (uint32_t *)p->format_type_ptr;
	int primary = p->plane_id == FAKE_PLANE_PRIMARY;

	if (!primary && p->plane_id != FAKE_PLANE_CURSOR)
		return (fake_invalid());
	p->crtc_id = primary ? FAKE_CRTC_ID : 0;
	p->fb_id = 0;
	p->possible_crtcs = primary ? 1 : 0;
	p->gamma_size = 0;
	p->count_format_types = primary ? 2 : 1;
	if (formats == NULL)
		return (0);
	if (primary)
		*formats++ = DRM_FORMAT_XRGB8888;
	*formats = DRM_FORMAT_ARGB8888;
	return (0);
}

static int
fake_object_properties(struct drm_mode_obj_get_properties *p)
{
	if (p->obj_type == DRM_MODE_OBJECT_CONNECTOR &&
	    p->obj_id == FAKE_CONNECTOR_ID) {
		p->count_props = FAKE_N_CONNECTOR_PROPS;
		if (p->props_ptr != 0)
			fill_prop_values((uint32_t *)p->props_ptr,
			    (uint64_t *)p->prop_values_ptr);
		return (0);
	}
	if (p->obj_type == DRM_MODE_OBJECT_PLANE &&
	    p->obj_id == FAKE_PLANE_PRIMARY) {
		p->count_props = 1;
		if (p->props_ptr != 0) {
			*(uint32_t *)p->props_ptr = FAKE_PROP_IN_FORMATS;
			*(uint64_t *)p->prop_values_ptr = FAKE_BLOB_IN_FORMATS;
		}
		return (0);
	}
	if (p->obj_type == DRM_MODE_OBJECT_CRTC ||
	    p->obj_type == DRM_MODE_OBJECT_ENCODER ||
	    (p->obj_type == DRM_MODE_OBJECT_PLANE &&
	     p->obj_id == FAKE_PLANE_CURSOR)) {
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
		return (-1);
	}
}
