/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ptx_lower.h"

/* Public PTX ISA, prmt. Each column is one output byte. Pack the
 * four possible source indices for that byte into one lookup word. */
enum { BYTE_BITS = 8, WORD_BITS = 32, SELECT_BITS = 4, INDEX_MASK = 7,
    SIGN_INDEX = 8, MODE_MASK = 3, BYTE_COUNT = 4 };
static const struct permutation {
	const char *name;
	const char *order[BYTE_COUNT];
} modes[] = {
	{ .name = "prmt.b32" },
	{ .name = "prmt.b32.f4e", .order = {"0123", "1234", "2345", "3456"} },
	{ .name = "prmt.b32.b4e", .order = {"0765", "1076", "2107", "3210"} },
	{ .name = "prmt.b32.rc8", .order = {"0000", "1111", "2222", "3333"} },
	{ .name = "prmt.b32.ecl", .order = {"0123", "1123", "2223", "3333"} },
	{ .name = "prmt.b32.ecr", .order = {"0000", "0111", "0122", "0123"} },
	{ .name = "prmt.b32.rc16", .order = {"0101", "2323", "0101", "2323"} }
};

static void
selector(FILE *out, const struct permutation *mode, unsigned pos, const char *c)
{
	unsigned packed = 0, j;

	if (mode->order[0] == NULL) {
		fprintf(out, "shr.u32 %%__cn_s,%s,%u;", c, pos * SELECT_BITS);
		return;
	}
	for (j = 0; j < BYTE_COUNT; j++)
		packed |= (unsigned)(mode->order[j][pos] - '0') << (j * SELECT_BITS);
	fprintf(out, "and.b32 %%__cn_s,%s,%u; mul.lo.u32 %%__cn_s,%%__cn_s,%u;"
	    "shr.u32 %%__cn_s,%u,%%__cn_s;", c, MODE_MASK, SELECT_BITS, packed);
}

static void
copy_byte(FILE *out, unsigned pos, bool extend)
{
	fprintf(out, "and.b32 %%__cn_n,%%__cn_s,%u;"
	    "mul.lo.u32 %%__cn_n,%%__cn_n,%u;"
	    "shr.u64 %%__cn_y,%%__cn_x,%%__cn_n;"
	    "cvt.u32.u64 %%__cn_t,%%__cn_y;", INDEX_MASK, BYTE_BITS);
	if (extend) {
		/* Select the sign-filled byte by masked XOR. */
		fprintf(out, "and.b32 %%__cn_s,%%__cn_s,%u;"
		    "shr.u32 %%__cn_s,%%__cn_s,%u; sub.u32 %%__cn_s,0,%%__cn_s;"
		    "shl.b32 %%__cn_n,%%__cn_t,%u; shr.s32 %%__cn_n,%%__cn_n,%u;"
		    "xor.b32 %%__cn_n,%%__cn_n,%%__cn_t;"
		    "and.b32 %%__cn_n,%%__cn_n,%%__cn_s;"
		    "xor.b32 %%__cn_t,%%__cn_t,%%__cn_n;",
		    SIGN_INDEX, SELECT_BITS - 1, WORD_BITS - BYTE_BITS, WORD_BITS - 1);
	}
	fprintf(out, "and.b32 %%__cn_t,%%__cn_t,%u;"
	    "shl.b32 %%__cn_t,%%__cn_t,%u; or.b32 %%__cn_r,%%__cn_r,%%__cn_t;",
	    UINT8_MAX, pos * BYTE_BITS);
}

bool
ptx_permute(FILE *out, const char *op, size_t len, const char *dst,
    const char *lo, const char *hi, const char *c)
{
	size_t i;
	unsigned pos;

	for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++)
		if (strlen(modes[i].name) == len && !memcmp(modes[i].name, op, len))
			break;
	if (i == sizeof(modes) / sizeof(modes[0]))
		return (false);
	fprintf(out, "{ .reg .b64 %%__cn_x; .reg .b64 %%__cn_y;"
	    ".reg .b32 %%__cn_r; .reg .b32 %%__cn_s;"
	    ".reg .b32 %%__cn_n; .reg .b32 %%__cn_t; mov.b32 %%__cn_r,0;"
	    "cvt.u64.u32 %%__cn_x,%s; cvt.u64.u32 %%__cn_y,%s;"
	    "shl.b64 %%__cn_y,%%__cn_y,%u; or.b64 %%__cn_x,%%__cn_x,%%__cn_y;",
	    lo, hi, WORD_BITS);
	for (pos = 0; pos < BYTE_COUNT; pos++) {
		selector(out, &modes[i], pos, c);
		copy_byte(out, pos, modes[i].order[0] == NULL);
	}
	fprintf(out, "mov.b32 %s,%%__cn_r; }", dst);
	return (true);
}

void
ptx_funnel(FILE *out, const char *dst, const char *lo, const char *hi,
    const char *count, bool left, bool wrap)
{
	fputs("{ .reg .b64 %__cn_x; .reg .b64 %__cn_y; .reg .b32 %__cn_n;", out);
	if (wrap)
		fprintf(out, "and.b32 %%__cn_n,%s,%u;", count, WORD_BITS - 1);
	else {
		/* Negating the high bits yields a negative word exactly when
		 * count >= WORD. Select WORD in that case by masked XOR. */
		enum { WORD_LOG2 = 5 };
		fprintf(out, ".reg .b32 %%__cn_t; shr.u32 %%__cn_n,%s,%u;"
		    "sub.u32 %%__cn_n,0,%%__cn_n; shr.s32 %%__cn_n,%%__cn_n,%u;"
		    "xor.b32 %%__cn_t,%s,%u; and.b32 %%__cn_n,%%__cn_n,%%__cn_t;"
		    "xor.b32 %%__cn_n,%%__cn_n,%s;", count, WORD_LOG2, WORD_BITS - 1,
		    count, WORD_BITS, count);
	}
	fprintf(out, "cvt.u64.u32 %%__cn_x,%s; cvt.u64.u32 %%__cn_y,%s;"
	    "shl.b64 %%__cn_y,%%__cn_y,%u; or.b64 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "%s %%__cn_x,%%__cn_x,%%__cn_n;",
	    lo, hi, WORD_BITS, left ? "shl.b64" : "shr.u64");
	if (left)
		fprintf(out, "shr.u64 %%__cn_x,%%__cn_x,%u;", WORD_BITS);
	fprintf(out, "cvt.u32.u64 %s,%%__cn_x; }", dst);
}
