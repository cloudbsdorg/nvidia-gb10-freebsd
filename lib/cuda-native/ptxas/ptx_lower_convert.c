/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>

#include "ptx_lower.h"

/* IEEE binary32 to binary16 and bfloat16. */
enum { HALF_BITS = 16, WORD_SIGN = 31, FRACTION = 23, HALF_FRACTION = 10,
    BIAS_DELTA = 127 - 15, HIDDEN = 1U << FRACTION,
    HALF_MIN_NORMAL = (BIAS_DELTA + 1) << FRACTION,
    HALF_OVERFLOW = (127 + 16) << FRACTION,
    HALF_INFINITY = 0x7c00, SINGLE_INFINITY = 0x7f800000 };

/* Round x right by n, adding half a unit minus one plus the retained
 * low bit. An exact tie then increments only an odd result. */
static void
round_even(FILE *out)
{
	fputs("shr.u32 %__cn_t,%__cn_x,%__cn_n;"
	    "and.b32 %__cn_t,%__cn_t,1;"
	    "sub.u32 %__cn_s,%__cn_n,1;"
	    "shl.b32 %__cn_s,1,%__cn_s;"
	    "sub.u32 %__cn_s,%__cn_s,1;"
	    "add.u32 %__cn_x,%__cn_x,%__cn_s;"
	    "add.u32 %__cn_x,%__cn_x,%__cn_t;"
	    "shr.u32 %__cn_x,%__cn_x,%__cn_n;", out);
}

/* For subnormals, restore the implicit bit and shift by one extra
 * place for each exponent below the normal range. When the shift
 * exceeds the significand width the rounded magnitude is zero. */
static void
binary16(FILE *out)
{
	enum { DROP = FRACTION - HALF_FRACTION,
	    ZERO_SHIFT = FRACTION + 2 };
	fprintf(out, "sub.u32 %%__cn_m,%%__cn_y,%u;"
	    "shr.s32 %%__cn_m,%%__cn_m,%u;"
	    "shr.u32 %%__cn_n,%%__cn_y,%u;"
	    "sub.u32 %%__cn_n,%u,%%__cn_n;"
	    "and.b32 %%__cn_n,%%__cn_n,%%__cn_m;"
	    "add.u32 %%__cn_n,%%__cn_n,%u;",
	    HALF_MIN_NORMAL, WORD_SIGN, FRACTION, BIAS_DELTA + 1, DROP);
	fprintf(out, "and.b32 %%__cn_s,%%__cn_y,%u;"
	    "or.b32 %%__cn_s,%%__cn_s,%u;"
	    "sub.u32 %%__cn_x,%%__cn_y,%u;"
	    "xor.b32 %%__cn_s,%%__cn_s,%%__cn_x;"
	    "and.b32 %%__cn_s,%%__cn_s,%%__cn_m;"
	    "xor.b32 %%__cn_x,%%__cn_s,%%__cn_x;",
	    HIDDEN - 1, HIDDEN, BIAS_DELTA << FRACTION);
	/* Cap the count even on backends that mask shifts to five bits. */
	fprintf(out, "sub.u32 %%__cn_t,%%__cn_n,%u;"
	    "shr.s32 %%__cn_t,%%__cn_t,%u;"
	    "xor.b32 %%__cn_n,%%__cn_n,%u;"
	    "and.b32 %%__cn_n,%%__cn_n,%%__cn_t;"
	    "xor.b32 %%__cn_n,%%__cn_n,%u;",
	    ZERO_SHIFT, WORD_SIGN, ZERO_SHIFT, ZERO_SHIFT);
	round_even(out);
	/* Larger finite inputs and infinity overflow to half infinity. */
	fprintf(out, "sub.u32 %%__cn_m,%%__cn_y,%u;"
	    "shr.s32 %%__cn_m,%%__cn_m,%u;"
	    "xor.b32 %%__cn_x,%%__cn_x,%u;"
	    "and.b32 %%__cn_x,%%__cn_x,%%__cn_m;"
	    "xor.b32 %%__cn_x,%%__cn_x,%u;",
	    HALF_OVERFLOW, WORD_SIGN, HALF_INFINITY, HALF_INFINITY);
}

static void
convert_lane(FILE *out, const char *src, bool bfloat)
{
	fprintf(out, "and.b32 %%__cn_y,%s,%u;", src, INT32_MAX);
	if (bfloat) {
		fprintf(out, "mov.b32 %%__cn_x,%%__cn_y;mov.u32 %%__cn_n,%u;",
		    HALF_BITS);
		round_even(out);
	} else
		binary16(out);
	/* Reattach the sign except for NaNs, which map to positive qNaN. */
	fprintf(out, "shr.u32 %%__cn_s,%s,%u;and.b32 %%__cn_s,%%__cn_s,%u;"
	    "or.b32 %%__cn_x,%%__cn_x,%%__cn_s;"
	    "sub.u32 %%__cn_m,%u,%%__cn_y;shr.s32 %%__cn_m,%%__cn_m,%u;"
	    "or.b32 %%__cn_x,%%__cn_x,%%__cn_m;"
	    "and.b32 %%__cn_m,%%__cn_m,%u;"
	    "xor.b32 %%__cn_x,%%__cn_x,%%__cn_m;",
	    src, HALF_BITS, 1U << (HALF_BITS - 1), SINGLE_INFINITY,
	    WORD_SIGN, ~((unsigned)INT16_MAX));
}

void
ptx_pack(FILE *out, bool bfloat, const char *dst, const char *a, const char *b)
{
	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y; .reg .b32 %__cn_t;"
	    ".reg .b32 %__cn_s; .reg .b32 %__cn_m; .reg .b32 %__cn_n;"
	    ".reg .b32 %__cn_r;", out);
	convert_lane(out, a, bfloat);
	fprintf(out, "shl.b32 %%__cn_r,%%__cn_x,%u;", HALF_BITS);
	convert_lane(out, b, bfloat);
	fprintf(out, "or.b32 %s,%%__cn_r,%%__cn_x; }", dst);
}

/* TF32 retains ten fraction bits. Adding half a unit to the magnitude
 * rounds ties away from zero for either sign. Test for NaNs first so
 * rounding a payload cannot turn it into an infinity or a zero. */
void
ptx_tf32(FILE *out, const char *dst, const char *src)
{
	enum { TF32_FRACTION = 10,
	    DROP = FRACTION - TF32_FRACTION,
	    HALF_UNIT = 1U << (DROP - 1) };
	const unsigned keep = UINT32_MAX << DROP;

	fprintf(out, "{ .reg .b32 %%__cn_x; .reg .b32 %%__cn_y;"
	    "and.b32 %%__cn_y,%s,%u;sub.u32 %%__cn_y,%u,%%__cn_y;"
	    "shr.s32 %%__cn_y,%%__cn_y,%u;add.u32 %%__cn_x,%s,%u;"
	    "and.b32 %%__cn_x,%%__cn_x,%u;or.b32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "shl.b32 %%__cn_y,%%__cn_y,%u;xor.b32 %s,%%__cn_x,%%__cn_y; }",
	    src, INT32_MAX, SINGLE_INFINITY, WORD_SIGN, src, HALF_UNIT, keep,
	    WORD_SIGN, dst);
}
