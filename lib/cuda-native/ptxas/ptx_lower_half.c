/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>

#include "ptx_lower.h"

/* PTX ISA half-precision min and max, default NaN and subnormal rules. */
enum { LANE_BITS = 16, LANE_SIGN = LANE_BITS - 1, WORD_SIGN = 31,
    MAGNITUDE = INT16_MAX, F16_INFINITY = 0x7c00, BF16_INFINITY = 0x7f80 };

/* Convert sign-magnitude to a signed ordering key. Complementing the
 * negative magnitudes places negative zero just below positive zero. */
static void
key(FILE *out, const char *value, const char *rank, const char *nan,
    unsigned infinity)
{
	fprintf(out, "and.b32 %s,%s,%u;sub.u32 %s,%u,%s;"
	    "shr.s32 %s,%s,%u;", rank, value, MAGNITUDE, nan, infinity,
	    rank, nan, nan, WORD_SIGN);
	fprintf(out, "shr.u32 %s,%s,%u;mul.lo.u32 %s,%s,%u;"
	    "xor.b32 %s,%s,%s;shl.b32 %s,%s,%u;shr.s32 %s,%s,%u;",
	    rank, value, LANE_SIGN, rank, rank, MAGNITUDE, rank, rank,
	    value, rank, rank, LANE_BITS, rank, rank, LANE_BITS);
}

static void
extract(FILE *out, const char *reg, const char *src, unsigned offset,
    bool packed)
{
	if (!packed)
		fprintf(out, "cvt.u32.u16 %s,%s;", reg, src);
	else if (offset)
		fprintf(out, "shr.u32 %s,%s,%u;", reg, src, offset);
	else
		fprintf(out, "and.b32 %s,%s,%u;", reg, src, UINT16_MAX);
}

static void
extreme_lane(FILE *out, bool maximum, unsigned infinity)
{
	key(out, "%__cn_x", "%__cn_t", "%__cn_n", infinity);
	key(out, "%__cn_y", "%__cn_s", "%__cn_m", infinity);
	/* The difference of two signed halfword keys fits in a word.
	 * Select x when the comparison holds or y alone is NaN. */
	fprintf(out, "sub.u32 %%__cn_t,%s,%s;shr.s32 %%__cn_t,%%__cn_t,%u;",
	    maximum ? "%__cn_s" : "%__cn_t", maximum ? "%__cn_t" : "%__cn_s",
	    WORD_SIGN);
	fputs("or.b32 %__cn_t,%__cn_t,%__cn_m;"
	    "not.b32 %__cn_s,%__cn_n;and.b32 %__cn_t,%__cn_t,%__cn_s;"
	    "xor.b32 %__cn_x,%__cn_x,%__cn_y;"
	    "and.b32 %__cn_x,%__cn_x,%__cn_t;"
	    "xor.b32 %__cn_x,%__cn_x,%__cn_y;", out);
	/* Both NaNs give the positive canonical quiet NaN. */
	fprintf(out, "and.b32 %%__cn_n,%%__cn_n,%%__cn_m;"
	    "or.b32 %%__cn_x,%%__cn_x,%%__cn_n;"
	    "and.b32 %%__cn_n,%%__cn_n,%u;"
	    "xor.b32 %%__cn_x,%%__cn_x,%%__cn_n;", ~((unsigned)MAGNITUDE));
}

void
ptx_extreme(FILE *out, bool maximum, bool bfloat, bool packed,
    const char *dst, const char *a, const char *b)
{
	unsigned offset;

	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y; .reg .b32 %__cn_t;"
	    ".reg .b32 %__cn_s; .reg .b32 %__cn_m; .reg .b32 %__cn_n;"
	    ".reg .b32 %__cn_r;", out);
	for (offset = 0; offset < (packed ? 2 * LANE_BITS : LANE_BITS);
	    offset += LANE_BITS) {
		extract(out, "%__cn_x", a, offset, packed);
		extract(out, "%__cn_y", b, offset, packed);
		extreme_lane(out, maximum, bfloat ? BF16_INFINITY : F16_INFINITY);
		if (!offset)
			fputs("mov.b32 %__cn_r,%__cn_x;", out);
		else
			fprintf(out, "shl.b32 %%__cn_x,%%__cn_x,%u;"
			    "or.b32 %%__cn_r,%%__cn_r,%%__cn_x;", offset);
	}
	fprintf(out, "%s %s,%%__cn_r; }", packed ? "mov.b32" : "cvt.u16.u32", dst);
}
