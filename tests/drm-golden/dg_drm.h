/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: MIT
 *
 * dg_drm.h - the part of the DRM uAPI drm-golden(8) speaks, written out so
 * the tool builds with the base cc and no package headers (Track #2381).
 *
 * The layouts, ioctl numbers and names here are the MIT uAPI that libdrm's
 * drm.h, drm_mode.h and drm_fourcc.h publish (Copyright 1999-2020 the DRM
 * authors, MIT); only the members drm-golden reads or writes are declared.
 * NVIDIA's driver ioctls keep their own header beside this file
 * (nvidia-drm-ioctl.h, MIT, copied verbatim), and it includes <drm/drm.h>,
 * which the include/drm/drm.h shim in this directory answers with this file.
 *
 * Rule: every number below is the uAPI's number.  Nothing here is ours.
 */

#ifndef DG_DRM_H
#define DG_DRM_H

#include <sys/types.h>
#include <sys/ioctl.h>

#include <stdint.h>

/* Tell NVIDIA's MIT nvidia-drm-ioctl.h this is a BSD build, so its FENCE and
 * DMABUF request codes are the real DRM_IO numbers and not 0. */
#ifndef NV_BSD
#define NV_BSD
#endif

#define DRM_IOCTL_BASE		'd'
#define DRM_COMMAND_BASE	0x40

#define DRM_IOW(nr, type)	_IOW(DRM_IOCTL_BASE, (nr), type)
#define DRM_IOR(nr, type)	_IOR(DRM_IOCTL_BASE, (nr), type)
#define DRM_IOWR(nr, type)	_IOWR(DRM_IOCTL_BASE, (nr), type)
#define DRM_IO(nr)		_IO(DRM_IOCTL_BASE, (nr))

struct drm_version {
	int		version_major;
	int		version_minor;
	int		version_patchlevel;
	size_t		name_len;
	char		*name;
	size_t		date_len;
	char		*date;
	size_t		desc_len;
	char		*desc;
};

struct drm_unique {
	size_t		unique_len;
	char		*unique;
};

struct drm_get_cap {
	uint64_t	capability;
	uint64_t	value;
};

struct drm_set_client_cap {
	uint64_t	capability;
	uint64_t	value;
};

struct drm_auth {
	uint32_t	magic;
};

#define DRM_IOCTL_VERSION		DRM_IOWR(0x00, struct drm_version)
#define DRM_IOCTL_GET_UNIQUE		DRM_IOWR(0x01, struct drm_unique)
#define DRM_IOCTL_GET_MAGIC		DRM_IOR(0x02, struct drm_auth)
#define DRM_IOCTL_GET_CAP		DRM_IOWR(0x0c, struct drm_get_cap)
#define DRM_IOCTL_SET_CLIENT_CAP	DRM_IOW(0x0d, struct drm_set_client_cap)
#define DRM_IOCTL_AUTH_MAGIC		DRM_IOW(0x11, struct drm_auth)
#define DRM_IOCTL_SET_MASTER		DRM_IO(0x1e)
#define DRM_IOCTL_DROP_MASTER		DRM_IO(0x1f)

#define DRM_CAP_DUMB_BUFFER		0x01
#define DRM_CAP_VBLANK_HIGH_CRTC	0x02
#define DRM_CAP_DUMB_PREFERRED_DEPTH	0x03
#define DRM_CAP_DUMB_PREFER_SHADOW	0x04
#define DRM_CAP_PRIME			0x05
#define DRM_CAP_TIMESTAMP_MONOTONIC	0x06
#define DRM_CAP_ASYNC_PAGE_FLIP		0x07
#define DRM_CAP_CURSOR_WIDTH		0x08
#define DRM_CAP_CURSOR_HEIGHT		0x09
#define DRM_CAP_ADDFB2_MODIFIERS	0x10
#define DRM_CAP_PAGE_FLIP_TARGET	0x11
#define DRM_CAP_CRTC_IN_VBLANK_EVENT	0x12
#define DRM_CAP_SYNCOBJ			0x13
#define DRM_CAP_SYNCOBJ_TIMELINE	0x14
#define DRM_CAP_ATOMIC_ASYNC_PAGE_FLIP	0x15

#define DRM_CLIENT_CAP_STEREO_3D		1
#define DRM_CLIENT_CAP_UNIVERSAL_PLANES		2
#define DRM_CLIENT_CAP_ATOMIC			3
#define DRM_CLIENT_CAP_ASPECT_RATIO		4
#define DRM_CLIENT_CAP_WRITEBACK_CONNECTORS	5
#define DRM_CLIENT_CAP_CURSOR_PLANE_HOTSPOT	6
#define DRM_CLIENT_CAP_PLANE_COLOR_PIPELINE	7

struct drm_mode_modeinfo {
	uint32_t	clock;
	uint16_t	hdisplay;
	uint16_t	hsync_start;
	uint16_t	hsync_end;
	uint16_t	htotal;
	uint16_t	hskew;
	uint16_t	vdisplay;
	uint16_t	vsync_start;
	uint16_t	vsync_end;
	uint16_t	vtotal;
	uint16_t	vscan;
	uint32_t	vrefresh;
	uint32_t	flags;
	uint32_t	type;
	char		name[32];
};

struct drm_mode_card_res {
	uint64_t	fb_id_ptr;
	uint64_t	crtc_id_ptr;
	uint64_t	connector_id_ptr;
	uint64_t	encoder_id_ptr;
	uint32_t	count_fbs;
	uint32_t	count_crtcs;
	uint32_t	count_connectors;
	uint32_t	count_encoders;
	uint32_t	min_width;
	uint32_t	max_width;
	uint32_t	min_height;
	uint32_t	max_height;
};

struct drm_mode_crtc {
	uint64_t	set_connectors_ptr;
	uint32_t	count_connectors;
	uint32_t	crtc_id;
	uint32_t	fb_id;
	uint32_t	x;
	uint32_t	y;
	uint32_t	gamma_size;
	uint32_t	mode_valid;
	struct drm_mode_modeinfo mode;
};

struct drm_mode_get_encoder {
	uint32_t	encoder_id;
	uint32_t	encoder_type;
	uint32_t	crtc_id;
	uint32_t	possible_crtcs;
	uint32_t	possible_clones;
};

struct drm_mode_get_connector {
	uint64_t	encoders_ptr;
	uint64_t	modes_ptr;
	uint64_t	props_ptr;
	uint64_t	prop_values_ptr;
	uint32_t	count_modes;
	uint32_t	count_props;
	uint32_t	count_encoders;
	uint32_t	encoder_id;
	uint32_t	connector_id;
	uint32_t	connector_type;
	uint32_t	connector_type_id;
	uint32_t	connection;
	uint32_t	mm_width;
	uint32_t	mm_height;
	uint32_t	subpixel;
	uint32_t	pad;
};

struct drm_mode_get_plane_res {
	uint64_t	plane_id_ptr;
	uint32_t	count_planes;
};

struct drm_mode_get_plane {
	uint32_t	plane_id;
	uint32_t	crtc_id;
	uint32_t	fb_id;
	uint32_t	possible_crtcs;
	uint32_t	gamma_size;
	uint32_t	count_format_types;
	uint64_t	format_type_ptr;
};

struct drm_mode_obj_get_properties {
	uint64_t	props_ptr;
	uint64_t	prop_values_ptr;
	uint32_t	count_props;
	uint32_t	obj_id;
	uint32_t	obj_type;
};

#define DRM_PROP_NAME_LEN	32

struct drm_mode_property_enum {
	uint64_t	value;
	char		name[DRM_PROP_NAME_LEN];
};

struct drm_mode_get_property {
	uint64_t	values_ptr;
	uint64_t	enum_blob_ptr;
	uint32_t	prop_id;
	uint32_t	flags;
	char		name[DRM_PROP_NAME_LEN];
	uint32_t	count_values;
	uint32_t	count_enum_blobs;
};

struct drm_mode_get_blob {
	uint32_t	blob_id;
	uint32_t	length;
	uint64_t	data;
};

struct drm_mode_create_dumb {
	uint32_t	height;
	uint32_t	width;
	uint32_t	bpp;
	uint32_t	flags;
	uint32_t	handle;
	uint32_t	pitch;
	uint64_t	size;
};

struct drm_mode_map_dumb {
	uint32_t	handle;
	uint32_t	pad;
	uint64_t	offset;
};

struct drm_mode_destroy_dumb {
	uint32_t	handle;
};

struct drm_mode_fb_cmd2 {
	uint32_t	fb_id;
	uint32_t	width;
	uint32_t	height;
	uint32_t	pixel_format;
	uint32_t	flags;
	uint32_t	handles[4];
	uint32_t	pitches[4];
	uint32_t	offsets[4];
	uint64_t	modifier[4];
};

struct drm_mode_crtc_page_flip {
	uint32_t	crtc_id;
	uint32_t	fb_id;
	uint32_t	flags;
	uint32_t	reserved;
	uint64_t	user_data;
};

struct drm_event {
	uint32_t	type;
	uint32_t	length;
};

struct drm_event_vblank {
	struct drm_event	base;
	uint64_t		user_data;
	uint32_t		sequence;
	uint32_t		reserved;
	uint32_t		tv_sec;
	uint32_t		tv_usec;
};

#define DRM_EVENT_VBLANK		0x01
#define DRM_EVENT_FLIP_COMPLETE		0x02
#define DRM_EVENT_CRTC_SEQUENCE		0x03

#define DRM_MODE_OBJECT_CRTC		0xcccccccc
#define DRM_MODE_OBJECT_CONNECTOR	0xc0c0c0c0
#define DRM_MODE_OBJECT_ENCODER		0xe0e0e0e0
#define DRM_MODE_OBJECT_PROPERTY	0xb0b0b0b0
#define DRM_MODE_OBJECT_FB		0xfbfbfbfb
#define DRM_MODE_OBJECT_BLOB		0xbbbbbbbb
#define DRM_MODE_OBJECT_PLANE		0xeeeeeeee

#define DRM_MODE_PROP_PENDING		(1u << 0)
#define DRM_MODE_PROP_RANGE		(1u << 1)
#define DRM_MODE_PROP_IMMUTABLE		(1u << 2)
#define DRM_MODE_PROP_ENUM		(1u << 3)
#define DRM_MODE_PROP_BLOB		(1u << 4)
#define DRM_MODE_PROP_BITMASK		(1u << 5)
#define DRM_MODE_PROP_OBJECT		(1u << 6)
#define DRM_MODE_PROP_SIGNED_RANGE	(2u << 6)
#define DRM_MODE_PROP_ATOMIC		0x80000000u

#define DRM_MODE_CONNECTOR_Unknown	0
#define DRM_MODE_CONNECTOR_VGA		1
#define DRM_MODE_CONNECTOR_DVII		2
#define DRM_MODE_CONNECTOR_DVID		3
#define DRM_MODE_CONNECTOR_DVIA		4
#define DRM_MODE_CONNECTOR_Composite	5
#define DRM_MODE_CONNECTOR_SVIDEO	6
#define DRM_MODE_CONNECTOR_LVDS		7
#define DRM_MODE_CONNECTOR_Component	8
#define DRM_MODE_CONNECTOR_9PinDIN	9
#define DRM_MODE_CONNECTOR_DisplayPort	10
#define DRM_MODE_CONNECTOR_HDMIA	11
#define DRM_MODE_CONNECTOR_HDMIB	12
#define DRM_MODE_CONNECTOR_TV		13
#define DRM_MODE_CONNECTOR_eDP		14
#define DRM_MODE_CONNECTOR_VIRTUAL	15
#define DRM_MODE_CONNECTOR_DSI		16
#define DRM_MODE_CONNECTOR_DPI		17
#define DRM_MODE_CONNECTOR_WRITEBACK	18

#define DRM_MODE_ENCODER_NONE		0
#define DRM_MODE_ENCODER_DAC		1
#define DRM_MODE_ENCODER_TMDS		2
#define DRM_MODE_ENCODER_LVDS		3
#define DRM_MODE_ENCODER_TVDAC		4
#define DRM_MODE_ENCODER_VIRTUAL	5
#define DRM_MODE_ENCODER_DSI		6
#define DRM_MODE_ENCODER_DPMST		7
#define DRM_MODE_ENCODER_DPI		8

#define DRM_MODE_CONNECTED		1
#define DRM_MODE_DISCONNECTED		2
#define DRM_MODE_UNKNOWNCONNECTION	3

#define DRM_FORMAT_XRGB8888	0x34325258u
#define DRM_FORMAT_ARGB8888	0x34325241u
#define DRM_FORMAT_RGB565	0x36314752u

#define DRM_FORMAT_MOD_LINEAR		0ULL
#define DRM_FORMAT_MOD_INVALID		0x00ffffffffffffffULL

struct drm_format_modifier_blob {
	uint32_t	version;
	uint32_t	flags;
	uint32_t	count_formats;
	uint32_t	formats_offset;
	uint32_t	count_modifiers;
	uint32_t	modifiers_offset;
};

struct drm_format_modifier {
	uint64_t	formats;
	uint32_t	offset;
	uint32_t	pad;
	uint64_t	modifier;
};

#define DRM_IOCTL_MODE_GETRESOURCES	DRM_IOWR(0xA0, struct drm_mode_card_res)
#define DRM_IOCTL_MODE_GETCRTC		DRM_IOWR(0xA1, struct drm_mode_crtc)
#define DRM_IOCTL_MODE_GETENCODER	DRM_IOWR(0xA6, struct drm_mode_get_encoder)
#define DRM_IOCTL_MODE_GETCONNECTOR	DRM_IOWR(0xA7, struct drm_mode_get_connector)
#define DRM_IOCTL_MODE_GETPROPERTY	DRM_IOWR(0xAA, struct drm_mode_get_property)
#define DRM_IOCTL_MODE_GETPROPBLOB	DRM_IOWR(0xAC, struct drm_mode_get_blob)
#define DRM_IOCTL_MODE_CREATE_DUMB	DRM_IOWR(0xB2, struct drm_mode_create_dumb)
#define DRM_IOCTL_MODE_MAP_DUMB		DRM_IOWR(0xB3, struct drm_mode_map_dumb)
#define DRM_IOCTL_MODE_DESTROY_DUMB	DRM_IOWR(0xB4, struct drm_mode_destroy_dumb)
#define DRM_IOCTL_MODE_GETPLANERESOURCES DRM_IOWR(0xB5, struct drm_mode_get_plane_res)
#define DRM_IOCTL_MODE_GETPLANE		DRM_IOWR(0xB6, struct drm_mode_get_plane)
#define DRM_IOCTL_MODE_ADDFB2		DRM_IOWR(0xB8, struct drm_mode_fb_cmd2)
#define DRM_IOCTL_MODE_OBJ_GETPROPERTIES	DRM_IOWR(0xB9, struct drm_mode_obj_get_properties)
#define DRM_IOCTL_MODE_PAGE_FLIP	DRM_IOWR(0xB0, struct drm_mode_crtc_page_flip)
#define DRM_IOCTL_MODE_RMFB		DRM_IOWR(0xAF, unsigned int)

#define DRM_MODE_PAGE_FLIP_EVENT	0x01

#endif /* DG_DRM_H */
