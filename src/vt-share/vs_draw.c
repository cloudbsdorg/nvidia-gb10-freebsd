/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_internal.h"

static void
vs_store32(uintptr_t address, uint32_t value)
{

	*(volatile uint32_t *)address = value;
}

static void
vs_store16(uintptr_t address, uint16_t value)
{

	*(volatile uint16_t *)address = value;
}

static void
vs_store8(uintptr_t address, uint8_t value)
{

	*(volatile uint8_t *)address = value;
}

static const struct vsc_store_ops vs_store_ops = {
	.store32 = vs_store32,
	.store16 = vs_store16,
	.store8 = vs_store8
};

static void
vs_blit_rect(struct vt_share_softc *sc, uint32_t x, uint32_t y, uint32_t w,
    uint32_t h, int fill, uint32_t background, int force_panic)
{
	struct vt_share_live_set *set;
	struct vt_share_live_entry *entry;
	struct epoch_tracker tracker;
	struct vsc_canvas canvas;
	struct vsc_rect rect;
	u_int i;
	int unlocked;

	if (w == 0 || h == 0)
		return;
	unlocked = force_panic || KERNEL_PANICKED() || kdb_active;
	if (!unlocked)
		epoch_enter_preempt(sc->vs_epoch, &tracker);
	set = (struct vt_share_live_set *)atomic_load_acq_ptr(
	    (uintptr_t *)&sc->vs_live);
	if (set != NULL) {
		if (x >= set->cw || y >= set->ch)
			goto out;
		if (w > set->cw - x)
			w = set->cw - x;
		if (h > set->ch - y)
			h = set->ch - y;
		canvas.pixels = set->canvas;
		canvas.w = set->cw;
		canvas.h = set->ch;
		rect.x = x;
		rect.y = y;
		rect.w = w;
		rect.h = h;
		/* Time: O(live outputs * clipped area * scale^2). Space: O(1). */
		for (i = 0; i < set->count; i++) {
			entry = &set->entries[i];
			if (atomic_load_acq_int(&entry->output->parked) != 0)
				continue;
			if (fill)
				vsc_fill(&entry->core, entry->output->vbase,
				    background, &vs_store_ops);
			vsc_blit(&entry->core, entry->output->vbase, &canvas,
			    &rect, &vs_store_ops);
		}
	}
out:
	if (!unlocked)
		epoch_exit_preempt(sc->vs_epoch, &tracker);
}

void
vs_blit_all(struct vt_share_softc *sc, int fill, uint32_t background,
    int force_panic)
{

	vs_blit_rect(sc, 0, 0, sc->vs_cw, sc->vs_ch, fill, background,
	    force_panic);
}

static void
vs_blit_clipped(struct vt_share_softc *sc, int64_t x, int64_t y,
    int64_t width, int64_t height)
{

	if (width <= 0 || height <= 0 || x >= sc->vs_cw || y >= sc->vs_ch)
		return;
	if (x < 0) {
		width += x;
		x = 0;
	}
	if (y < 0) {
		height += y;
		y = 0;
	}
	if (width <= 0 || height <= 0)
		return;
	if (width > (int64_t)sc->vs_cw - x)
		width = (int64_t)sc->vs_cw - x;
	if (height > (int64_t)sc->vs_ch - y)
		height = (int64_t)sc->vs_ch - y;
	vs_blit_rect(sc, (uint32_t)x, (uint32_t)y, (uint32_t)width,
	    (uint32_t)height, 0, 0, 0);
}

static void
vs_blit_text_area(struct vt_share_softc *sc, struct vt_device *vd,
    const struct vt_window *vw, const term_rect_t *area)
{
	int64_t x, y, width, height;

	if (vw == NULL || vw->vw_font == NULL || area == NULL) {
		vs_blit_all(sc, 0, 0, 0);
		return;
	}
#ifndef SC_NO_CUTPASTE
	if (vd->vd_mshown) {
		vs_blit_all(sc, 0, 0, 0);
		return;
	}
#else
	(void)vd;
#endif
	if (area->tr_end.tp_col <= area->tr_begin.tp_col ||
	    area->tr_end.tp_row <= area->tr_begin.tp_row)
		return;
	x = (int64_t)area->tr_begin.tp_col * vw->vw_font->vf_width +
	    vw->vw_draw_area.tr_begin.tp_col;
	y = (int64_t)area->tr_begin.tp_row * vw->vw_font->vf_height +
	    vw->vw_draw_area.tr_begin.tp_row;
	width = (int64_t)(area->tr_end.tp_col - area->tr_begin.tp_col) *
	    vw->vw_font->vf_width;
	height = (int64_t)(area->tr_end.tp_row - area->tr_begin.tp_row) *
	    vw->vw_font->vf_height;
	vs_blit_clipped(sc, x, y, width, height);
}

static int
vs_init(struct vt_device *vd)
{

	return (vt_fb_init(vd));
}

static void
vs_fini(struct vt_device *vd, void *softc)
{

	vt_fb_fini(vd, softc);
}

static void
vs_blank(struct vt_device *vd, term_color_t color)
{
	struct vt_share_softc *sc;

	sc = vd->vd_softc;
	vt_fb_blank(vd, color);
	vs_blit_all(sc, 1, sc->vs_canvas.fb_cmap[color], 0);
}

static void
vs_drawrect(struct vt_device *vd, int x1, int y1, int x2, int y2, int fill,
    term_color_t color)
{

	vt_fb_drawrect(vd, x1, y1, x2, y2, fill, color);
	vs_blit_clipped(vd->vd_softc, x1, y1, (int64_t)x2 - x1 + 1,
	    (int64_t)y2 - y1 + 1);
}

static void
vs_setpixel(struct vt_device *vd, int x, int y, term_color_t color)
{

	vt_fb_setpixel(vd, x, y, color);
	vs_blit_clipped(vd->vd_softc, x, y, 1, 1);
}

static void
vs_bitblt_text(struct vt_device *vd, const struct vt_window *vw,
    const term_rect_t *area)
{

	vt_fb_bitblt_text(vd, vw, area);
	vs_blit_text_area(vd->vd_softc, vd, vw, area);
}

static void
vs_invalidate_text(struct vt_device *vd, const term_rect_t *area)
{

	vt_fb_invalidate_text(vd, area);
	vs_blit_text_area(vd->vd_softc, vd, vd->vd_curwindow, area);
}

static void
vs_bitblt_bitmap(VS_BITBLT_BMP_PARAMS)
{

	vt_fb_bitblt_bitmap(vd, vw, pattern, mask, width, height, x, y, fg, bg);
	vs_blit_clipped(vd->vd_softc, x, y, width, height);
}

static int
vs_bitblt_argb(struct vt_device *vd, const struct vt_window *vw,
    const uint8_t *argb, unsigned int width, unsigned int height,
    unsigned int x, unsigned int y)
{
	int error;

	error = vt_fb_bitblt_argb(vd, vw, argb, width, height, x, y);
	if (error == 0)
		vs_blit_clipped(vd->vd_softc, x, y, width, height);
	return (error);
}

static void
vs_postswitch(struct vt_device *vd)
{
	struct vt_share_softc *sc;

	sc = vd->vd_softc;
	vt_fb_postswitch(vd);
	vs_blit_all(sc, 1, sc->vs_canvas.fb_cmap[TC_BLACK], 0);
}

static void
vs_suspend(struct vt_device *vd)
{

	vt_suspend(vd);
}

static void
vs_resume(struct vt_device *vd)
{
	struct vt_share_softc *sc;

	sc = vd->vd_softc;
	vt_resume(vd);
	vs_blit_all(sc, 1, sc->vs_canvas.fb_cmap[TC_BLACK], 0);
}

struct vt_driver vt_share_driver = {
	.vd_name = "vt_share",
	.vd_init = vs_init,
	.vd_fini = vs_fini,
	.vd_blank = vs_blank,
	.vd_drawrect = vs_drawrect,
	.vd_setpixel = vs_setpixel,
	.vd_bitblt_text = vs_bitblt_text,
	.vd_invalidate_text = vs_invalidate_text,
	.vd_bitblt_bmp = vs_bitblt_bitmap,
	.vd_bitblt_argb = vs_bitblt_argb,
	.vd_postswitch = vs_postswitch,
	.vd_suspend = vs_suspend,
	.vd_resume = vs_resume,
	.vd_priority = VD_PRIORITY_GENERIC + 15,
};
