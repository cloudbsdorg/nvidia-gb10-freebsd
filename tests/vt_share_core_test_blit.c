/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

struct write_record {
	uintptr_t address;
	uint32_t value;
	unsigned int size;
};

struct mock_fb {
	uint8_t *raw;
	uint8_t *bytes;
	size_t raw_size;
	size_t size;
	uint32_t width, height, stride, bpp;
	struct write_record *records;
	size_t record_cap;
	size_t nrecords;
};

static struct mock_fb *active_fb;

static void
record_store(uintptr_t address, uint32_t value, unsigned int size)
{
	struct mock_fb *fb = active_fb;
	size_t off, row, column, i;
	unsigned int alignment = size == 4 ? 4 : (size == 2 ? 2 : 1);

	CHECK(fb != NULL, "store callback has active output");
	if (fb == NULL)
		return;
	CHECK(address % alignment == 0, "store address alignment");
	CHECK(address >= (uintptr_t)fb->bytes, "store is not below output");
	if (address < (uintptr_t)fb->bytes)
		return;
	off = (size_t)(address - (uintptr_t)fb->bytes);
	CHECK(off <= fb->size && size <= fb->size - off,
	    "store is within output allocation");
	if (off > fb->size || size > fb->size - off)
		return;
	row = off / fb->stride;
	column = off % fb->stride;
	CHECK(row < fb->height && column + size <= fb->width * (fb->bpp / 8),
	    "store is within an active output pixel");
	if (fb->nrecords < fb->record_cap) {
		fb->records[fb->nrecords].address = address;
		fb->records[fb->nrecords].value = value;
		fb->records[fb->nrecords].size = size;
	}
	fb->nrecords++;
	/* Time: O(bytes in one store). Space: O(1). */
	for (i = 0; i < size; i++)
		fb->bytes[off + i] = (uint8_t)(value >> (8 * i));
}

static void
test_store32(uintptr_t address, uint32_t value)
{

	record_store(address, value, 4);
}

static void
test_store16(uintptr_t address, uint16_t value)
{

	record_store(address, value, 2);
}

static void
test_store8(uintptr_t address, uint8_t value)
{

	record_store(address, value, 1);
}

static const struct vsc_store_ops test_ops = {
	.store32 = test_store32,
	.store16 = test_store16,
	.store8 = test_store8
};

static uint32_t
reference_convert(const struct vsc_output *o, uint32_t xrgb)
{
	uint32_t r, g, b, packed;

	r = (xrgb >> 16) & 0xff;
	g = (xrgb >> 8) & 0xff;
	b = xrgb & 0xff;
	packed = 0;
	if (o->rlen != 0)
		packed |= (r >> (8 - o->rlen)) << o->roff;
	if (o->glen != 0)
		packed |= (g >> (8 - o->glen)) << o->goff;
	if (o->blen != 0)
		packed |= (b >> (8 - o->blen)) << o->boff;
	return (packed);
}

static void
reference_write(uint8_t *bytes, size_t size, uintptr_t base, uintptr_t address,
    uint32_t value, unsigned int width)
{
	size_t off;
	unsigned int i;

	CHECK(address >= base, "reference store lower bound");
	if (address < base)
		return;
	off = (size_t)(address - base);
	CHECK(off <= size && width <= size - off, "reference store upper bound");
	if (off > size || width > size - off)
		return;
	/* Time: O(bytes in one reference store). Space: O(1). */
	for (i = 0; i < width; i++)
		bytes[off + i] = (uint8_t)(value >> (8 * i));
}

static size_t
reference_pixel(uint8_t *bytes, size_t size, uintptr_t base,
    const struct vsc_output *o, uintptr_t obase, int64_t x, int64_t y,
    uint32_t xrgb)
{
	uint32_t packed;
	uintptr_t address;
	uint32_t bytes_per_pixel;

	if (x < 0 || y < 0 || x >= o->width || y >= o->height)
		return (0);
	packed = reference_convert(o, xrgb);
	bytes_per_pixel = o->bpp / 8;
	address = obase + (uintptr_t)y * o->stride +
	    (uintptr_t)x * bytes_per_pixel;
	if (o->bpp == 24) {
		reference_write(bytes, size, base, address, packed & 0xff, 1);
		reference_write(bytes, size, base, address + 1, (packed >> 8) & 0xff,
		    1);
		reference_write(bytes, size, base, address + 2, (packed >> 16) & 0xff,
		    1);
		return (3);
	}
	if (o->bpp != 16 && o->bpp != 32)
		return (0);
	reference_write(bytes, size, base, address, packed, bytes_per_pixel);
	return (1);
}

static size_t
reference_fill(uint8_t *bytes, size_t size, uintptr_t base,
    const struct vsc_output *o, uintptr_t obase, uint32_t xrgb)
{
	int64_t x, y;
	size_t writes = 0;

	/* Time: O(output width * output height). Space: O(1). */
	for (y = 0; y < o->height; y++) {
		for (x = 0; x < o->width; x++)
			writes += reference_pixel(bytes, size, base, o, obase, x, y,
			    xrgb);
	}
	return (writes);
}

/* The bytes the oracle writes: the buffer, its size and the address it stands for. */
struct ref_target {
	uint8_t *bytes;
	size_t size;
	uintptr_t base;
};

static size_t
reference_blit(const struct ref_target *t, const struct vsc_output *o,
    uintptr_t obase, const struct vsc_canvas *canvas,
    const struct vsc_rect *rect)
{
	uint32_t cx, cy, ex, ey, w, h;
	uint32_t sx, sy;
	int64_t dx, dy, start_x, start_y;
	size_t writes = 0;

	if (rect->x >= canvas->w || rect->y >= canvas->h)
		return (0);
	w = rect->w > canvas->w - rect->x ? canvas->w - rect->x : rect->w;
	h = rect->h > canvas->h - rect->y ? canvas->h - rect->y : rect->h;
	/* Time: O(clipped canvas pixels * scale squared). Space: O(1). */
	for (cy = rect->y; cy < rect->y + h; cy++) {
		for (cx = rect->x; cx < rect->x + w; cx++) {
			start_x = (int64_t)o->off_x + (int64_t)o->scale * cx;
			start_y = (int64_t)o->off_y + (int64_t)o->scale * cy;
			for (sy = 0; sy < o->scale; sy++) {
				for (sx = 0; sx < o->scale; sx++) {
					dx = start_x + sx;
					dy = start_y + sy;
					writes += reference_pixel(t->bytes, t->size, t->base,
					    o, obase, dx, dy,
					    canvas->pixels[(size_t)cy * canvas->w + cx]);
				}
			}
		}
	}
	ex = rect->x + w;
	ey = rect->y + h;
	CHECK(ex >= rect->x && ey >= rect->y,
	    "reference clipped rectangle did not overflow");
	return (writes);
}

#define GUARD_BYTES 16

#define GUARD_PATTERN 0xa5

#define FILL_PIXEL 0x00112233

#define RAW_CAP 8192

#define RECORD_CAP 16384

/* One blit case: the canvas, the rectangle and whether the output is filled first. */
struct blit_case {
	struct vsc_canvas canvas;
	struct vsc_rect rect;
	int fill_first;
};

static struct blit_case
make_case(const uint32_t *pixels, uint32_t cw, uint32_t ch, uint32_t x,
    uint32_t y, uint32_t w, uint32_t h, int fill_first)
{
	struct blit_case bc;

	bc.canvas.pixels = pixels;
	bc.canvas.w = cw;
	bc.canvas.h = ch;
	bc.rect.x = x;
	bc.rect.y = y;
	bc.rect.w = w;
	bc.rect.h = h;
	bc.fill_first = fill_first;
	return (bc);
}

static void
run_blit_case(const char *name, struct vsc_output *o,
    const struct blit_case *bc)
{
	uint8_t actual_raw[RAW_CAP], expected_raw[RAW_CAP];
	struct write_record records[RECORD_CAP];
	struct mock_fb fb;
	struct ref_target expected;
	uintptr_t obase;
	size_t output_size, raw_size, expected_writes;
	unsigned int before = failures;

	output_size = (size_t)o->stride * o->height;
	raw_size = output_size + 2 * GUARD_BYTES;
	CHECK(raw_size <= RAW_CAP, "mock output capacity");
	if (raw_size > RAW_CAP)
		return;
	memset(actual_raw, GUARD_PATTERN, raw_size);
	memset(expected_raw, GUARD_PATTERN, raw_size);
	memset(&fb, 0, sizeof(fb));
	fb.raw = actual_raw;
	fb.bytes = actual_raw + GUARD_BYTES;
	fb.raw_size = raw_size;
	fb.size = output_size;
	fb.width = o->width;
	fb.height = o->height;
	fb.stride = o->stride;
	fb.bpp = o->bpp;
	fb.records = records;
	fb.record_cap = RECORD_CAP;
	obase = (uintptr_t)fb.bytes;
	expected.bytes = expected_raw + GUARD_BYTES;
	expected.size = output_size;
	expected.base = (uintptr_t)expected.bytes;
	active_fb = &fb;
	expected_writes = 0;
	if (bc->fill_first) {
		vsc_fill(o, obase, FILL_PIXEL, &test_ops);
		expected_writes += reference_fill(expected.bytes, output_size,
		    expected.base, o, expected.base, FILL_PIXEL);
	}
	vsc_blit(o, obase, &bc->canvas, &bc->rect, &test_ops);
	expected_writes += reference_blit(&expected, o, expected.base,
	    &bc->canvas, &bc->rect);
	active_fb = NULL;
	CHECK(fb.nrecords == expected_writes, "one correctly sized store per pixel");
	CHECK(fb.nrecords <= fb.record_cap, "write record capacity");
	CHECK(memcmp(actual_raw, expected_raw, raw_size) == 0,
	    "pixel bytes, padding and guard pattern");
	group_ok(before, name);
}

void
test_blit(void)
{
	unsigned int before = failures;
	struct vsc_output o;
	struct blit_case bc;
	uint32_t canvas[16];
	size_t i;

	/* Time: O(test canvas size). Space: O(1). */
	for (i = 0; i < sizeof(canvas) / sizeof(canvas[0]); i++)
		canvas[i] = 0x00000000 | (uint32_t)(0x10203040u + i * 0x01010101u);
	/* The conversion checks use independent constants. */
	o = make_output("pci0:0:0:0/a");
	CHECK(vsc_convert(&o, 0x00a1b2c3) == 0x00a1b2c3, "XRGB8888 conversion");
	o.bpp = 16;
	o.roff = 11;
	o.rlen = 5;
	o.goff = 5;
	o.glen = 6;
	o.boff = 0;
	o.blen = 5;
	CHECK(vsc_convert(&o, 0x00a1b2c3) == 0xa598, "RGB565 conversion");
	o.bpp = 24;
	o.roff = 0;
	o.rlen = 8;
	o.goff = 8;
	o.glen = 8;
	o.boff = 16;
	o.blen = 8;
	CHECK(vsc_convert(&o, 0x00a1b2c3) == 0xc3b2a1, "BGR24 packed conversion");

	o = make_output("pci0:0:0:0/a");
	o.width = 4;
	o.height = 3;
	o.stride = 16;
	o.scale = 1;
	bc = make_case(canvas, 4, 3, 0, 0, 4, 3, 0);
	run_blit_case("blit XRGB8888 with independent per-pixel oracle", &o, &bc);

	o.width = 3;
	o.height = 2;
	o.bpp = 16;
	o.stride = 6;
	o.roff = 11;
	o.rlen = 5;
	o.goff = 5;
	o.glen = 6;
	o.boff = 0;
	o.blen = 5;
	bc = make_case(canvas, 3, 2, 0, 0, 3, 2, 0);
	run_blit_case("blit RGB565 with independent per-pixel oracle", &o, &bc);

	o.width = 2;
	o.height = 2;
	o.bpp = 24;
	o.stride = 8;
	o.roff = 0;
	o.rlen = 8;
	o.goff = 8;
	o.glen = 8;
	o.boff = 16;
	o.blen = 8;
	bc = make_case(canvas, 2, 2, 0, 0, 2, 2, 0);
	run_blit_case("blit BGR24 low packed byte first and preserve padding", &o, &bc);

	o = make_output("pci0:0:0:0/a");
	o.width = 8;
	o.height = 6;
	o.stride = 32;
	o.scale = 2;
	o.off_x = 2;
	o.off_y = 1;
	bc = make_case(canvas, 2, 2, 0, 0, 2, 2, 1);
	run_blit_case("scale two, centring, fill and guarded border", &o, &bc);

	o.width = 5;
	o.height = 5;
	o.stride = 20;
	o.scale = 2;
	o.off_x = 0;
	o.off_y = 0;
	bc = make_case(canvas, 3, 3, 1, 1, UINT32_MAX, UINT32_MAX, 0);
	run_blit_case("scale two cropped at right and bottom with canvas clipping", &o, &bc);

	o.width = 4;
	o.height = 4;
	o.stride = 16;
	o.scale = 2;
	o.off_x = -1;
	o.off_y = -1;
	bc = make_case(canvas, 3, 3, 0, 0, 3, 3, 0);
	run_blit_case("negative offsets cropped at left and top", &o, &bc);
	group_ok(before, "pixel conversion and all blit formats");
}

void
test_blit_guards(void)
{
	unsigned int before = failures;
	struct vsc_output o;
	struct vsc_canvas canvas;
	struct vsc_rect rect;
	uint32_t pixel;

	o = make_output("pci0:0:0:0/a");
	o.scale = 1;
	pixel = 0;
	canvas.pixels = &pixel;
	canvas.w = 1;
	canvas.h = 1;
	rect.x = 0;
	rect.y = 0;
	rect.w = 1;
	rect.h = 1;
	active_fb = NULL;
	/* None of these may call a store (the mock would fail on no output). */
	vsc_blit(NULL, 0, &canvas, &rect, &test_ops);
	vsc_blit(&o, 0, NULL, &rect, &test_ops);
	vsc_blit(&o, 0, &canvas, NULL, &test_ops);
	vsc_blit(&o, 0, &canvas, &rect, NULL);
	o.scale = 0;
	vsc_blit(&o, 0, &canvas, &rect, &test_ops);
	o.scale = 1;
	rect.x = 1;
	vsc_blit(&o, 0, &canvas, &rect, &test_ops);
	vsc_fill(NULL, 0, 0, &test_ops);
	vsc_fill(&o, 0, 0, NULL);
	group_ok(before, "blit and fill refuse missing arguments");
}
