/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_core_internal.h"

static uint32_t
vsc_channel(uint8_t channel, uint32_t length, uint32_t offset)
{

	if (length == 0 || offset >= VSC_WORD_BITS)
		return (0);
	if (length > VSC_BYTE_BITS)
		length = VSC_BYTE_BITS;
	return ((uint32_t)(channel >> (VSC_BYTE_BITS - length)) << offset);
}

uint32_t
vsc_convert(const struct vsc_output *o, uint32_t xrgb)
{
	uint32_t packed;

	if (o == NULL)
		return (0);
	packed = vsc_channel((uint8_t)(xrgb >> VSC_XRGB_RED_SHIFT), o->rlen, o->roff);
	packed |= vsc_channel((uint8_t)(xrgb >> VSC_XRGB_GREEN_SHIFT), o->glen, o->goff);
	packed |= vsc_channel((uint8_t)xrgb, o->blen, o->boff);
	return (packed);
}

static void
vsc_store_rgb24(uintptr_t address, uint32_t packed,
    const struct vsc_store_ops *ops)
{
	unsigned int byte;

	/* Time: O(bytes per pixel). Space: O(1). */
	for (byte = 0; byte < VSC_RGB24_BYTES; byte++)
		ops->store8(address + byte,
		    (uint8_t)(packed >> (byte * VSC_BYTE_BITS)));
}

static void
vsc_store_pixel(const struct vsc_output *o, uintptr_t address, uint32_t packed,
    const struct vsc_store_ops *ops)
{

	switch (o->bpp) {
	case VSC_BPP_XRGB32:
		if (ops->store32 != NULL)
			ops->store32(address, packed);
		break;
	case VSC_BPP_RGB16:
		if (ops->store16 != NULL)
			ops->store16(address, (uint16_t)packed);
		break;
	case VSC_BPP_RGB24:
		if (ops->store8 != NULL)
			vsc_store_rgb24(address, packed, ops);
		break;
	default:
		break;
	}
}

/* Draws one canvas pixel, scaled, at its place on the output. */
static void
vsc_blit_cell(const struct vsc_output *o, uintptr_t obase, uint32_t cx,
    uint32_t cy, uint32_t packed, const struct vsc_store_ops *ops)
{
	uint32_t sx, sy, bytes_per_pixel;
	int64_t dx, dy, start_x, start_y;
	uintptr_t address;

	bytes_per_pixel = o->bpp / VSC_BYTE_BITS;
	start_x = (int64_t)o->off_x + (int64_t)o->scale * cx;
	start_y = (int64_t)o->off_y + (int64_t)o->scale * cy;
	for (sy = 0; sy < o->scale; sy++) {
		for (sx = 0; sx < o->scale; sx++) {
			dx = start_x + sx;
			dy = start_y + sy;
			if (dx < 0 || dy < 0 || dx >= o->width || dy >= o->height)
				continue;
			address = obase + (uintptr_t)dy * o->stride +
			    (uintptr_t)dx * bytes_per_pixel;
			vsc_store_pixel(o, address, packed, ops);
		}
	}
}

void
vsc_blit(const struct vsc_output *o, uintptr_t obase,
    const struct vsc_canvas *canvas, const struct vsc_rect *rect,
    const struct vsc_store_ops *ops)
{
	uint32_t cx, cy, w, h;

	if (o == NULL || canvas == NULL || canvas->pixels == NULL ||
	    rect == NULL || ops == NULL || o->scale == 0 ||
	    rect->x >= canvas->w || rect->y >= canvas->h)
		return;
	w = rect->w > canvas->w - rect->x ? canvas->w - rect->x : rect->w;
	h = rect->h > canvas->h - rect->y ? canvas->h - rect->y : rect->h;
	/* Time: O(clipped rectangle area * scale^2). Space: O(1). */
	for (cy = rect->y; cy < rect->y + h; cy++) {
		for (cx = rect->x; cx < rect->x + w; cx++)
			vsc_blit_cell(o, obase, cx, cy, vsc_convert(o,
			    canvas->pixels[(size_t)cy * canvas->w + cx]), ops);
	}
}

void
vsc_fill(const struct vsc_output *o, uintptr_t obase, uint32_t pixel_xrgb,
    const struct vsc_store_ops *ops)
{
	uint32_t x, y, packed, bytes_per_pixel;
	uintptr_t address;

	if (o == NULL || ops == NULL)
		return;
	packed = vsc_convert(o, pixel_xrgb);
	bytes_per_pixel = o->bpp / VSC_BYTE_BITS;
	/* Time: O(output width * output height). Space: O(1). */
	for (y = 0; y < o->height; y++) {
		for (x = 0; x < o->width; x++) {
			address = obase + (uintptr_t)y * o->stride +
			    (uintptr_t)x * bytes_per_pixel;
			vsc_store_pixel(o, address, packed, ops);
		}
	}
}
