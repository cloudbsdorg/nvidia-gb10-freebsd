/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_core_internal.h"

static void
vsc_json_string(struct sbuf *sb, const char *text)
{
	static const char hex[] = "0123456789ABCDEF";
	const unsigned char *p;

	sbuf_putc(sb, '"');
	p = (const unsigned char *)text;
	/* Time: O(string length). Space: O(1). */
	while (*p != '\0') {
		if (*p == '"' || *p == '\\') {
			sbuf_putc(sb, '\\');
			sbuf_putc(sb, *p);
		} else if (*p < VSC_JSON_CONTROL_LIMIT) {
			sbuf_printf(sb, "\\u00%c%c", hex[*p >> VSC_NIBBLE_BITS],
			    hex[*p & VSC_NIBBLE_MASK]);
		} else {
			sbuf_putc(sb, *p);
		}
		p++;
	}
	sbuf_putc(sb, '"');
}

static void
vsc_json_nullable_string(struct sbuf *sb, const char *text)
{

	if (text == NULL || text[0] == '\0')
		sbuf_printf(sb, "null");
	else
		vsc_json_string(sb, text);
}

static const char *
vsc_mode_name(enum vsc_mode mode)
{

	switch (mode) {
	case VSC_MODE_ALL:
		return ("all");
	case VSC_MODE_PRIMARY:
		return ("primary");
	case VSC_MODE_LIST:
		return ("list");
	default:
		return ("all");
	}
}

static void
vsc_json_dimensions(struct sbuf *sb, const struct vsc_output *o, int present)
{

	if (present)
		sbuf_printf(sb, "\"width\":%u,\"height\":%u,\"bpp\":%u,",
		    (unsigned int)o->width, (unsigned int)o->height,
		    (unsigned int)o->bpp);
	else
		sbuf_printf(sb, "\"width\":null,\"height\":null,\"bpp\":null,");
}

static void
vsc_json_output(struct sbuf *sb, const struct vsc_output *o)
{
	int positioned;

	positioned = strcmp(o->state, VSC_STATE_LIVE) == 0 ||
	    strcmp(o->state, VSC_STATE_PARKED) == 0;
	sbuf_printf(sb, "{\"id\":");
	vsc_json_string(sb, o->id);
	sbuf_printf(sb, ",\"provider\":");
	vsc_json_string(sb, o->provider);
	sbuf_printf(sb, ",\"state\":");
	vsc_json_nullable_string(sb, o->state);
	sbuf_printf(sb, ",\"selected\":%s,\"primary\":%s,",
	    o->selected ? "true" : "false", o->primary ? "true" : "false");
	vsc_json_dimensions(sb, o, 1);
	if (positioned)
		sbuf_printf(sb, "\"scale\":%u,\"offset\":{\"x\":%d,\"y\":%d},",
		    (unsigned int)o->scale, (int)o->off_x, (int)o->off_y);
	else
		sbuf_printf(sb, "\"scale\":null,\"offset\":null,");
	sbuf_printf(sb, "\"memattr\":");
	vsc_json_nullable_string(sb, o->memattr);
	sbuf_printf(sb, ",\"verified\":%s,\"reason\":",
	    o->verified ? "true" : "false");
	vsc_json_nullable_string(sb, o->reason);
	sbuf_printf(sb, "}");
}

static void
vsc_json_absent(struct sbuf *sb, const char *id)
{

	sbuf_printf(sb, "{\"id\":");
	vsc_json_string(sb, id);
	sbuf_printf(sb, ",\"provider\":null,\"state\":\"" VSC_STATE_ABSENT "\","
	    "\"selected\":false,\"primary\":false,");
	vsc_json_dimensions(sb, NULL, 0);
	sbuf_printf(sb, "\"scale\":null,\"offset\":null,\"memattr\":null,"
	    "\"verified\":false,\"reason\":"
	    "\"no output with this id is registered\"}");
}

int
vsc_status_json(struct sbuf *sb, const struct vsc_config *cfg,
    const struct vsc_output *outs, unsigned int n, uint32_t cw, uint32_t ch,
    const char *const *absent, unsigned int nabsent)
{
	unsigned int i;
	const char *primary;

	if (sb == NULL || cfg == NULL || (outs == NULL && n != 0) ||
	    (absent == NULL && nabsent != 0))
		return (EINVAL);
	primary = NULL;
	/* Time: O(n + absent count + escaped string lengths). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (outs[i].primary) {
			primary = outs[i].id;
			break;
		}
	}
	sbuf_printf(sb, "{\"schema\":\"vt-share-status-1\",\"version\":"
	    "{\"string\":\"%s\",\"major\":%u,\"minor\":%u,\"patch\":%u},"
	    "\"abi\":%u,\"mode\":\"%s\",\"primary\":", VT_SHARE_VERSION_STRING,
	    VT_SHARE_VERSION_MAJOR, VT_SHARE_VERSION_MINOR, VT_SHARE_VERSION_PATCH,
	    VT_SHARE_ABI_VERSION, vsc_mode_name(cfg->mode));
	if (primary == NULL)
		sbuf_printf(sb, "null");
	else
		vsc_json_string(sb, primary);
	if (cfg->scale == 0)
		sbuf_printf(sb, ",\"scale\":\"auto\",");
	else
		sbuf_printf(sb, ",\"scale\":\"%u\",", cfg->scale);
	if (cw == 0 && ch == 0)
		sbuf_printf(sb, "\"canvas\":null,");
	else
		sbuf_printf(sb, "\"canvas\":{\"width\":%u,\"height\":%u},",
		    (unsigned int)cw, (unsigned int)ch);
	sbuf_printf(sb, "\"outputs\":[");
	for (i = 0; i < n; i++) {
		if (i != 0)
			sbuf_putc(sb, ',');
		vsc_json_output(sb, &outs[i]);
	}
	for (i = 0; i < nabsent; i++) {
		if (n != 0 || i != 0)
			sbuf_putc(sb, ',');
		vsc_json_absent(sb, absent[i]);
	}
	sbuf_printf(sb, "]}");
	return (sbuf_error(sb));
}
