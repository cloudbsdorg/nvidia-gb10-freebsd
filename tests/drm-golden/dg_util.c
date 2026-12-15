/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_util.c - the named values drm-golden(8) prints and records (Track #2381).
 * Every value the tool reports with a meaning has a name here: identities,
 * errnos, caps, client caps, property types, connector and encoder types,
 * connection states, event types and pixel formats.  A fixture is compared by
 * these names as well as by the numbers, so a renamed value is a difference.
 */

#include "dg.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>

/*
 * Each name table is one text: "value:name" words separated by spaces, the
 * value in C notation.  A table is data, not code, so a new name is one word.
 */
#define NAME_RING	8
#define NAME_LEN	32

static const char cap_text[] =
	"0x01:dumb_buffer 0x02:vblank_high_crtc 0x03:dumb_preferred_depth "
	"0x04:dumb_prefer_shadow 0x05:prime 0x06:timestamp_monotonic "
	"0x07:async_page_flip 0x08:cursor_width 0x09:cursor_height "
	"0x10:addfb2_modifiers 0x11:page_flip_target 0x12:crtc_in_vblank_event "
	"0x13:syncobj 0x14:syncobj_timeline 0x15:atomic_async_page_flip";

static const char client_cap_text[] =
	"1:stereo_3d 2:universal_planes 3:atomic 4:aspect_ratio "
	"5:writeback_connectors 6:cursor_plane_hotspot 7:plane_color_pipeline";

static const char connector_text[] =
	"0:unknown 1:vga 2:dvi_i 3:dvi_d 4:dvi_a 5:composite 6:s_video 7:lvds "
	"8:component 9:9pin_din 10:display_port 11:hdmi_a 12:hdmi_b 13:tv "
	"14:edp 15:virtual 16:dsi 17:dpi 18:writeback";

static const char encoder_text[] =
	"0:none 1:dac 2:tmds 3:lvds 4:tvdac 5:virtual 6:dsi 7:dpmst 8:dpi";

static const char connection_text[] =
	"1:connected 2:disconnected 3:unknown";

static const char event_text[] =
	"1:vblank 2:flip_complete 3:crtc_sequence";

static const char format_text[] =
	"0x34325258:xrgb8888 0x34325241:argb8888 0x36314752:rgb565";

static const char errno_text[] =
	"0:0 1:EPERM 2:ENOENT 3:ESRCH 5:EIO 9:EBADF 11:EAGAIN 12:ENOMEM "
	"13:EACCES 14:EFAULT 16:EBUSY 17:EEXIST 19:ENODEV 22:EINVAL "
	"25:ENOTTY 27:EFBIG 28:ENOSPC 34:ERANGE 45:EOPNOTSUPP "
	"60:ETIMEDOUT 75:EOVERFLOW 78:ENOSYS";

/*
 * The name of VALUE in TABLE, copied into a ring slot so that several names
 * can be printed from one call; NULL when the table has no such value.
 */
static const char *
lookup(const char *table, uint64_t value)
{
	static char ring[NAME_RING][NAME_LEN];
	static unsigned slot;
	const char *word = table;
	char *end;
	size_t len;

	while (*word != '\0') {
		if (strtoull(word, &end, 0) == value && *end == ':') {
			len = strcspn(end + 1, " ");
			if (len >= NAME_LEN)
				len = NAME_LEN - 1;
			slot = (slot + 1) % NAME_RING;
			memcpy(ring[slot], end + 1, len);
			ring[slot][len] = '\0';
			return (ring[slot]);
		}
		word += strcspn(word, " ");
		word += strspn(word, " ");
	}
	return (NULL);
}

static const char *
named(const char *table, uint64_t value)
{
	const char *name = lookup(table, value);

	return (name != NULL ? name : "unknown");
}

const char *
dg_identity_name(enum dg_identity id)
{
	switch (id) {
	case DG_ID_UNGRANTED: return ("ungranted");
	case DG_ID_GRANTED: return ("granted");
	case DG_ID_ROOT: return ("root");
	default: return ("unknown");
	}
}

const char *
dg_errno_name(int errnum)
{
	static char unknown[NAME_RING][NAME_LEN];
	static unsigned slot;
	const char *name;

	name = lookup(errno_text, (uint64_t)(errnum < 0 ? -errnum : errnum));
	if (name != NULL)
		return (name);
	slot = (slot + 1) % NAME_RING;
	snprintf(unknown[slot], sizeof(unknown[slot]), "E%d", errnum);
	return (unknown[slot]);
}

const char *
dg_cap_name(uint64_t cap)
{
	return (named(cap_text, cap));
}

const char *
dg_client_cap_name(uint64_t cap)
{
	return (named(client_cap_text, cap));
}

const char *
dg_prop_type_name(uint32_t flags)
{
	if ((flags & DRM_MODE_PROP_OBJECT) != 0)
		return ("object");
	if ((flags & DRM_MODE_PROP_SIGNED_RANGE) == DRM_MODE_PROP_SIGNED_RANGE)
		return ("signed_range");
	if ((flags & DRM_MODE_PROP_RANGE) != 0)
		return ("range");
	if ((flags & DRM_MODE_PROP_ENUM) != 0)
		return ("enum");
	if ((flags & DRM_MODE_PROP_BITMASK) != 0)
		return ("bitmask");
	if ((flags & DRM_MODE_PROP_BLOB) != 0)
		return ("blob");
	return ("unknown");
}

const char *
dg_connector_type_name(uint32_t type)
{
	return (named(connector_text, type));
}

const char *
dg_encoder_type_name(uint32_t type)
{
	return (named(encoder_text, type));
}

const char *
dg_connection_name(uint32_t connection)
{
	return (named(connection_text, connection));
}

const char *
dg_event_type_name(uint32_t type)
{
	return (named(event_text, type));
}

const char *
dg_format_name(uint32_t fourcc)
{
	return (named(format_text, fourcc));
}

static int
hex_group(const char *s, size_t len)
{
	size_t i;

	if (strlen(s) != len)
		return (0);
	for (i = 0; i < len; i++)
		if (!isxdigit((unsigned char)s[i]))
			return (0);
	return (1);
}

int
dg_busid_normalise(const char *in, char *out, size_t outlen)
{
	const char *p = in;
	char domain[5], bus[3], slot[3], func[2];
	char buf[DG_MAX_NAME];

	if (p == NULL || *p == '\0')
		return (-1);
	if (strncmp(p, "pci:", 4) == 0)
		p += 4;
	if (strlen(p) == 7) {
		snprintf(buf, sizeof(buf), "0000:%s", p);
		p = buf;
	}
	if (strlen(p) != 12)
		return (-1);
	memcpy(domain, p, 4);
	memcpy(bus, p + 5, 2);
	memcpy(slot, p + 8, 2);
	memcpy(func, p + 11, 1);
	domain[4] = bus[2] = slot[2] = func[1] = '\0';
	if (p[4] != ':' || p[7] != ':' || p[10] != '.')
		return (-1);
	if (!hex_group(domain, 4) || !hex_group(bus, 2) ||
	    !hex_group(slot, 2) || !hex_group(func, 1))
		return (-1);
	snprintf(out, outlen, "%s:%s:%s.%s", domain, bus, slot, func);
	return (0);
}

uint32_t
dg_fnv1a32(const unsigned char *data, size_t len)
{
	uint32_t hash = 2166136261u;
	size_t i;

	for (i = 0; i < len; i++) {
		hash ^= data[i];
		hash *= 16777619u;
	}
	return (hash);
}

void
dg_hex(const unsigned char *data, size_t len, char *out, size_t outlen)
{
	static const char digits[] = "0123456789abcdef";
	size_t i;

	if (outlen == 0)
		return;
	if (len * 2 + 1 > outlen)
		len = (outlen - 1) / 2;
	for (i = 0; i < len; i++) {
		out[i * 2] = digits[data[i] >> 4];
		out[i * 2 + 1] = digits[data[i] & 0x0f];
	}
	out[len * 2] = '\0';
}

int
dg_modeset_knob(void)
{
	int value;
	size_t len = sizeof(value);

	if (dg_modeset_override >= 0)
		return (dg_modeset_override);
	if (sysctlbyname("hw.nvidiadrm.modeset", &value, &len, NULL, 0) != 0)
		return (-1);
	return (value);
}

/* The location string of a PCI device ("slot=0 function=0 dbsf=pci0:1:0:0
 * handle=...") as its domain, bus, slot and function; 0, or -1. */
int
dg_pci_location_parse(const char *location, unsigned *domain, unsigned *bus,
    unsigned *slot, unsigned *func)
{
	static const char key[] = "dbsf=pci";
	const char *p = strstr(location, key);

	if (p == NULL)
		return (-1);
	return (sscanf(p + sizeof(key) - 1, "%u:%u:%u:%u", domain, bus, slot,
	    func) == 4 ? 0 : -1);
}

/* One numeric field of a pnpinfo string ("vendor=0x10de device=0x24b7 ...").
 * The name is a whole word, so "vendor" never reads "subvendor". */
int
dg_pnp_field(const char *pnp, const char *name, unsigned *value)
{
	size_t len = strlen(name);
	const char *p = pnp;
	char *end;

	while ((p = strstr(p, name)) != NULL) {
		if ((p == pnp || p[-1] == ' ') && p[len] == '=') {
			unsigned long v = strtoul(p + len + 1, &end, 0);

			if (end == p + len + 1)
				return (-1);
			*value = (unsigned)v;
			return (0);
		}
		p += len;
	}
	return (-1);
}
