/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_core_internal.h"

static uint32_t
vsc_clamp_canvas(uint32_t value, uint32_t maximum)
{

	if (value < 1)
		return (1);
	if (value > maximum)
		return (maximum);
	return (value);
}

/* What the live outputs say about the canvas. */
struct vsc_layout_scan {
	uint32_t auto_w, auto_h;	/* the smallest live width and height */
	int primary;			/* index of the primary output, or -1 */
	int live;			/* outputs that draw */
};

static void
vsc_layout_scan(struct vsc_output *outs, unsigned int n,
    struct vsc_layout_scan *scan)
{
	unsigned int i;

	scan->auto_w = 0;
	scan->auto_h = 0;
	scan->primary = -1;
	scan->live = 0;
	/* Time: O(n). Space: O(1). */
	for (i = 0; i < n; i++) {
		outs[i].scale = 0;
		outs[i].off_x = 0;
		outs[i].off_y = 0;
		if (outs[i].primary)
			scan->primary = (int)i;
		if (!outs[i].selected || outs[i].parked)
			continue;
		if (scan->live == 0 || outs[i].width < scan->auto_w)
			scan->auto_w = outs[i].width;
		if (scan->live == 0 || outs[i].height < scan->auto_h)
			scan->auto_h = outs[i].height;
		scan->live++;
	}
}

static void
vsc_canvas_size(const struct vsc_config *cfg, const struct vsc_output *outs,
    const struct vsc_layout_scan *scan, uint32_t max_w, uint32_t max_h,
    uint32_t *cw, uint32_t *ch)
{

	switch (cfg->canvas.kind) {
	case VSC_CANVAS_PRIMARY:
		if (scan->primary >= 0) {
			*cw = outs[scan->primary].width;
			*ch = outs[scan->primary].height;
			break;
		}
		*cw = scan->auto_w;
		*ch = scan->auto_h;
		break;
	case VSC_CANVAS_FIXED:
		*cw = vsc_clamp_canvas(cfg->canvas.w, max_w);
		*ch = vsc_clamp_canvas(cfg->canvas.h, max_h);
		break;
	case VSC_CANVAS_AUTO:
	default:
		*cw = scan->auto_w;
		*ch = scan->auto_h;
		break;
	}
	if (*cw > max_w)
		*cw = max_w;
	if (*ch > max_h)
		*ch = max_h;
}

/* The scale and the centring offsets of one output on the canvas. */
static void
vsc_place_output(struct vsc_output *o, unsigned int fixed_scale, uint32_t cw,
    uint32_t ch)
{
	uint32_t scale_w, scale_h;
	int64_t dx, dy;

	if (fixed_scale != 0) {
		o->scale = fixed_scale;
	} else if (cw == 0 || ch == 0) {
		o->scale = VSC_SCALE_MIN;
	} else {
		scale_w = o->width / cw;
		scale_h = o->height / ch;
		o->scale = scale_w < scale_h ? scale_w : scale_h;
		if (o->scale < VSC_SCALE_MIN)
			o->scale = VSC_SCALE_MIN;
	}
	dx = (int64_t)o->width - (int64_t)o->scale * cw;
	dy = (int64_t)o->height - (int64_t)o->scale * ch;
	o->off_x = (int32_t)(dx / VSC_CENTRE_DIVISOR);
	o->off_y = (int32_t)(dy / VSC_CENTRE_DIVISOR);
}

int
vsc_layout(const struct vsc_config *cfg, struct vsc_output *outs,
    unsigned int n, uint32_t *cw, uint32_t *ch, uint32_t max_w,
    uint32_t max_h)
{
	struct vsc_layout_scan scan;
	unsigned int i;

	if (cfg == NULL || outs == NULL || cw == NULL || ch == NULL ||
	    max_w == 0 || max_h == 0)
		return (0);
	vsc_layout_scan(outs, n, &scan);
	if (scan.live == 0) {
		*cw = 0;
		*ch = 0;
		for (i = 0; i < n; i++) {
			if (outs[i].selected && outs[i].parked)
				outs[i].scale = cfg->scale == 0 ? 1 : cfg->scale;
		}
		return (0);
	}
	vsc_canvas_size(cfg, outs, &scan, max_w, max_h, cw, ch);
	/* Time: O(n). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (outs[i].selected)
			vsc_place_output(&outs[i], cfg->scale, *cw, *ch);
	}
	return (scan.live);
}
