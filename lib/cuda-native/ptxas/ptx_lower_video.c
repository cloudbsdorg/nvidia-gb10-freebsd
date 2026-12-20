/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <ctype.h>
#include <stdint.h>
#include <string.h>

#include "ptx_lower.h"

/* PTX SIMD video instructions with the default full write mask. */
enum video_op { VIDEO_ADD, VIDEO_SUB, VIDEO_AVERAGE, VIDEO_DISTANCE, VIDEO_MIN, VIDEO_MAX };
enum { WORD_BITS = 32, DOUBLE_BITS = WORD_BITS * PAIR };
static const struct video_form {
	const char *name;
	enum video_op operation;
	unsigned lanes;
} videos[] = {
	{ .name = "vadd.u32.u32.u32", .operation = VIDEO_ADD, .lanes = 1 },
	{ .name = "vsub.u32.u32.u32", .operation = VIDEO_SUB, .lanes = 1 },
	{ .name = "vabsdiff.u32.u32.u32", .operation = VIDEO_DISTANCE, .lanes = 1 },
	{ .name = "vmin.u32.u32.u32", .operation = VIDEO_MIN, .lanes = 1 },
	{ .name = "vmax.u32.u32.u32", .operation = VIDEO_MAX, .lanes = 1 },
#define FORM(opcode, action, count) \
	{ .name = opcode #count ".u32.u32.u32", .operation = action, .lanes = count }
	FORM("vadd", VIDEO_ADD, 2),
	FORM("vsub", VIDEO_SUB, 2),
	FORM("vavrg", VIDEO_AVERAGE, 2),
	FORM("vabsdiff", VIDEO_DISTANCE, 2),
	FORM("vmin", VIDEO_MIN, 2),
	FORM("vmax", VIDEO_MAX, 2),
	FORM("vadd", VIDEO_ADD, 4),
	FORM("vavrg", VIDEO_AVERAGE, 4),
	FORM("vabsdiff", VIDEO_DISTANCE, 4),
	FORM("vmin", VIDEO_MIN, 4),
	FORM("vmax", VIDEO_MAX, 4)
#undef FORM
};

static void
extract_lane(FILE *out, const char *dest, const char *src, unsigned shift,
    unsigned mask)
{
	fprintf(out, "shr.u32 %s,%s,%u; and.b32 %s,%s,%u;",
	    dest, src, shift, dest, dest, mask);
}

/* The widened difference always fits a signed word. Select by the
 * sign of the difference before narrowing the result back to a lane. */
static void
video_lane(FILE *out, enum video_op op, bool scalar)
{
	if (op == VIDEO_SUB) {
		fputs("sub.u32 %__cn_x,%__cn_x,%__cn_y;", out);
		return;
	}
	if (op == VIDEO_ADD || op == VIDEO_AVERAGE) {
		fputs("add.u32 %__cn_x,%__cn_x,%__cn_y;", out);
		if (op == VIDEO_AVERAGE)
			fputs("add.u32 %__cn_x,%__cn_x,1; shr.u32 %__cn_x,%__cn_x,1;", out);
		return;
	}
	if (scalar) {
		/* Full-width unsigned inputs need one more bit for the sign. */
		fprintf(out, "cvt.u64.u32 %%__cn_s,%%__cn_x; cvt.u64.u32 %%__cn_m,%%__cn_y;"
		    "sub.u64 %%__cn_s,%%__cn_s,%%__cn_m; cvt.u32.u64 %%__cn_t,%%__cn_s;"
		    "shr.s64 %%__cn_s,%%__cn_s,%u; cvt.u32.u64 %%__cn_n,%%__cn_s;",
		    DOUBLE_BITS - 1);
	} else
		fprintf(out, "sub.u32 %%__cn_t,%%__cn_x,%%__cn_y;"
		    "shr.s32 %%__cn_n,%%__cn_t,%u;", WORD_BITS - 1);
	if (op == VIDEO_DISTANCE)
		fputs("xor.b32 %__cn_x,%__cn_t,%__cn_n; sub.u32 %__cn_x,%__cn_x,%__cn_n;", out);
	else
		fprintf(out, "xor.b32 %%__cn_t,%%__cn_x,%%__cn_y;"
		    "and.b32 %%__cn_t,%%__cn_t,%%__cn_n; xor.b32 %%__cn_x,%%__cn_t,%s;",
		    op == VIDEO_MIN ? "%__cn_y" : "%__cn_x");
}

static void
packed_video(FILE *out, const struct video_form *form, const char *dst,
    const char *a, const char *b, const char *merge)
{
	unsigned width = WORD_BITS / form->lanes;
	unsigned mask = UINT32_MAX >> (WORD_BITS - width);

	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y; .reg .b32 %__cn_t;"
	    ".reg .b32 %__cn_n; .reg .b32 %__cn_r;", out);
	if (form->lanes == 1)
		fputs(".reg .b64 %__cn_s; .reg .b64 %__cn_m; mov.b32 %__cn_r,0;", out);
	else
		fprintf(out, "and.b32 %%__cn_r,%s,0;", merge);
	for (unsigned shift = 0; shift < WORD_BITS; shift += width) {
		extract_lane(out, "%__cn_x", a, shift, mask);
		extract_lane(out, "%__cn_y", b, shift, mask);
		video_lane(out, form->operation, form->lanes == 1);
		fprintf(out, "and.b32 %%__cn_x,%%__cn_x,%u; shl.b32 %%__cn_x,%%__cn_x,%u;"
		    "or.b32 %%__cn_r,%%__cn_r,%%__cn_x;", mask, shift);
	}
	fprintf(out, "mov.b32 %s,%%__cn_r; }", dst);
}

const char *
ptx_video(FILE *out, const char *p, const char *end)
{
	char dst[REGISTER_SIZE], a[REGISTER_SIZE], b[REGISTER_SIZE], merge[REGISTER_SIZE];

	for (size_t i = 0; i < sizeof(videos) / sizeof(videos[0]); i++) {
		const struct video_form *form = &videos[i];
		size_t n = strlen(form->name);

		if ((size_t)(end - p) <= n || memcmp(p, form->name, n) ||
		    !isspace((unsigned char)p[n]))
			continue;
		p = ptx_register(p + n, end, dst, ',');
		p = ptx_register(p, end, a, ',');
		p = ptx_register(p, end, b, form->lanes == 1 ? ';' : ',');
		/* No lane comes from the merge operand with the default mask. */
		if (form->lanes != 1)
			p = ptx_register(p, end, merge, ';');
		if (p)
			packed_video(out, form, dst, a, b, merge);
		return (p);
	}
	return (NULL);
}
