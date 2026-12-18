/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>
#include <string.h>

#include "ptx_lower.h"

/* IEEE binary32 to binary16 and bfloat16. */
enum { HALF_BITS = 16, WORD_SIGN = 31, FRACTION = 23, HALF_FRACTION = 10,
    BIAS_DELTA = 127 - 15, HIDDEN = 1U << FRACTION,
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
narrow(FILE *out, unsigned fraction, unsigned delta, unsigned limit,
    unsigned ceiling)
{
	enum { ZERO_SHIFT = FRACTION + 2 };
	fprintf(out, "sub.u32 %%__cn_m,%%__cn_y,%u;"
	    "shr.s32 %%__cn_m,%%__cn_m,%u;"
	    "shr.u32 %%__cn_n,%%__cn_y,%u;"
	    "sub.u32 %%__cn_n,%u,%%__cn_n;"
	    "and.b32 %%__cn_n,%%__cn_n,%%__cn_m;"
	    "add.u32 %%__cn_n,%%__cn_n,%u;",
	    (delta + 1) << FRACTION, WORD_SIGN, FRACTION, delta + 1,
	    FRACTION - fraction);
	fprintf(out, "and.b32 %%__cn_s,%%__cn_y,%u;"
	    "or.b32 %%__cn_s,%%__cn_s,%u;"
	    "sub.u32 %%__cn_x,%%__cn_y,%u;"
	    "xor.b32 %%__cn_s,%%__cn_s,%%__cn_x;"
	    "and.b32 %%__cn_s,%%__cn_s,%%__cn_m;"
	    "xor.b32 %%__cn_x,%%__cn_s,%%__cn_x;",
	    HIDDEN - 1, HIDDEN, delta << FRACTION);
	/* Cap the count even on backends that mask shifts to five bits. */
	fprintf(out, "sub.u32 %%__cn_t,%%__cn_n,%u;"
	    "shr.s32 %%__cn_t,%%__cn_t,%u;"
	    "xor.b32 %%__cn_n,%%__cn_n,%u;"
	    "and.b32 %%__cn_n,%%__cn_n,%%__cn_t;"
	    "xor.b32 %%__cn_n,%%__cn_n,%u;",
	    ZERO_SHIFT, WORD_SIGN, ZERO_SHIFT, ZERO_SHIFT);
	round_even(out);
	/* Clamp large magnitudes before the rounded exponent can wrap. */
	fprintf(out, "sub.u32 %%__cn_m,%%__cn_y,%u;"
	    "shr.s32 %%__cn_m,%%__cn_m,%u;"
	    "xor.b32 %%__cn_x,%%__cn_x,%u;"
	    "and.b32 %%__cn_x,%%__cn_x,%%__cn_m;"
	    "xor.b32 %%__cn_x,%%__cn_x,%u;",
	    limit, WORD_SIGN, ceiling, ceiling);
}

/* Combine the sign and magnitude, replacing any NaN with the
 * destination format's canonical positive quiet NaN. */
static void
finish_lane(FILE *out, unsigned last_number, unsigned nan)
{
	fprintf(out, "or.b32 %%__cn_x,%%__cn_x,%%__cn_s;"
	    "sub.u32 %%__cn_m,%u,%%__cn_y;shr.s32 %%__cn_m,%%__cn_m,%u;"
	    "or.b32 %%__cn_x,%%__cn_x,%%__cn_m;"
	    "and.b32 %%__cn_m,%%__cn_m,%u;"
	    "xor.b32 %%__cn_x,%%__cn_x,%%__cn_m;",
	    last_number, WORD_SIGN, ~nan);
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
		narrow(out, HALF_FRACTION, BIAS_DELTA, HALF_OVERFLOW,
		    HALF_INFINITY);
	/* Reattach the sign except for NaNs, which map to positive qNaN. */
	fprintf(out, "shr.u32 %%__cn_s,%s,%u;and.b32 %%__cn_s,%%__cn_s,%u;",
	    src, HALF_BITS, 1U << (HALF_BITS - 1));
	finish_lane(out, SINGLE_INFINITY, INT16_MAX);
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

/* PTX ISA alternate floating-point formats. E4M3 reserves only the
 * all-ones magnitude for NaN. E5M2 also encodes infinity. */
enum { BYTE_BITS = 8, BYTE_SIGN = 1U << (BYTE_BITS - 1),
    E4_FRACTION = 3, E5_FRACTION = 2, SINGLE_BIAS = 127,
    E4_BIAS = 7, E5_BIAS = 15, E4_MAX = 0x7e, E5_MAX = 0x7b,
    E4_MIN_NORMAL = 1U << E4_FRACTION, E5_INFINITY = E5_MAX + 1 };

static void
pack_byte(FILE *out, const char *src, bool e4)
{
	unsigned fraction = e4 ? E4_FRACTION : E5_FRACTION;
	unsigned delta = SINGLE_BIAS - (e4 ? E4_BIAS : E5_BIAS);
	unsigned maximum = e4 ? E4_MAX : E5_MAX;
	unsigned limit = (delta << FRACTION) + (maximum << (FRACTION - fraction));

	fprintf(out, "and.b32 %%__cn_y,%s,%u;", src, INT32_MAX);
	narrow(out, fraction, delta, limit, maximum);
	/* satfinite preserves the sign of infinity and canonicalizes NaNs. */
	fprintf(out, "shr.u32 %%__cn_s,%s,%u;and.b32 %%__cn_s,%%__cn_s,%u;",
	    src, WORD_SIGN + 1 - BYTE_BITS, BYTE_SIGN);
	finish_lane(out, SINGLE_INFINITY, INT8_MAX);
}

/* Normalize subnormals while widening E4M3 or binary16. For each
 * missing leading bit, double the fraction and decrement the exponent. */
static void
expand_magnitude(FILE *out, unsigned bias, unsigned unit, unsigned normal)
{
	unsigned threshold, step = unit / normal;

	fprintf(out, "add.u32 %%__cn_x,%%__cn_x,%u;", bias);
	for (threshold = normal; threshold > 1; threshold >>= 1) {
		fprintf(out, "sub.u32 %%__cn_t,%%__cn_y,%u;"
		    "shr.s32 %%__cn_m,%%__cn_t,%u;"
		    "and.b32 %%__cn_t,%%__cn_t,%%__cn_m;"
		    "mul.lo.u32 %%__cn_t,%%__cn_t,%u;"
		    "add.u32 %%__cn_x,%%__cn_x,%%__cn_t;",
		    threshold, WORD_SIGN, step);
		step <<= 1;
	}
	fprintf(out, "sub.u32 %%__cn_m,0,%%__cn_y;shr.s32 %%__cn_m,%%__cn_m,%u;"
	    "and.b32 %%__cn_x,%%__cn_x,%%__cn_m;", WORD_SIGN);
}

static void
unpack_byte(FILE *out, const char *src, bool e4, unsigned shift)
{
	unsigned fraction = e4 ? E4_FRACTION : E5_FRACTION;

	fprintf(out, "cvt.u32.u16 %%__cn_s,%s;shr.u32 %%__cn_s,%%__cn_s,%u;"
	    "and.b32 %%__cn_y,%%__cn_s,%u;and.b32 %%__cn_s,%%__cn_s,%u;"
	    "shl.b32 %%__cn_s,%%__cn_s,%u;shl.b32 %%__cn_x,%%__cn_y,%u;",
	    src, shift, INT8_MAX, BYTE_SIGN, HALF_BITS - BYTE_BITS,
	    HALF_FRACTION - fraction);
	if (e4)
		expand_magnitude(out, (E5_BIAS - E4_BIAS) << HALF_FRACTION,
		    1U << HALF_FRACTION, E4_MIN_NORMAL);
	finish_lane(out, e4 ? E4_MAX : E5_INFINITY, INT16_MAX);
}

void
ptx_fp8(FILE *out, bool e4, bool pack, const char *dst, const char *a,
    const char *b)
{
	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y; .reg .b32 %__cn_t;"
	    ".reg .b32 %__cn_s; .reg .b32 %__cn_m; .reg .b32 %__cn_n;"
	    ".reg .b32 %__cn_r;", out);
	if (pack) {
		pack_byte(out, a, e4);
		fprintf(out, "shl.b32 %%__cn_r,%%__cn_x,%u;", BYTE_BITS);
		pack_byte(out, b, e4);
		fprintf(out, "or.b32 %%__cn_r,%%__cn_r,%%__cn_x;"
		    "cvt.u16.u32 %s,%%__cn_r; }", dst);
	} else {
		unpack_byte(out, a, e4, BYTE_BITS);
		fprintf(out, "shl.b32 %%__cn_r,%%__cn_x,%u;", HALF_BITS);
		unpack_byte(out, a, e4, 0);
		fprintf(out, "or.b32 %s,%%__cn_r,%%__cn_x; }", dst);
	}
}

/* Binary16 infinities and NaNs need the all-ones binary32 exponent. */
static void
widen(FILE *out, bool bfloat, const char *a)
{
	enum { HALF_NORMAL = 1U << HALF_FRACTION,
	    BIAS = BIAS_DELTA << FRACTION };

	fprintf(out, ".reg .b32 %%__cn_x; .reg .b32 %%__cn_y;"
	    ".reg .b32 %%__cn_t; .reg .b32 %%__cn_s; .reg .b32 %%__cn_m;"
	    "cvt.u32.u16 %%__cn_y,%s;shl.b32 %%__cn_x,%%__cn_y,%u;",
	    a, HALF_BITS);
	if (!bfloat) {
		fprintf(out, "and.b32 %%__cn_s,%%__cn_x,%u;"
		    "and.b32 %%__cn_y,%%__cn_y,%u;"
		    "shl.b32 %%__cn_x,%%__cn_y,%u;",
		    1U << WORD_SIGN, INT16_MAX, FRACTION - HALF_FRACTION);
		expand_magnitude(out, BIAS, HIDDEN, HALF_NORMAL);
		fprintf(out, "sub.u32 %%__cn_t,%u,%%__cn_y;"
		    "shr.s32 %%__cn_t,%%__cn_t,%u;"
		    "and.b32 %%__cn_t,%%__cn_t,%u;"
		    "or.b32 %%__cn_x,%%__cn_x,%%__cn_t;"
		    "or.b32 %%__cn_x,%%__cn_x,%%__cn_s;",
		    HALF_INFINITY - 1, WORD_SIGN, SINGLE_INFINITY);
	}
}

void
ptx_mixed(FILE *out, bool subtract, bool bfloat, const char *dst,
    const char *a, const char *c)
{
	fputs("{ ", out);
	widen(out, bfloat, a);
	fprintf(out, "%s.rn.f32 %s,%%__cn_x,%s; }",
	    subtract ? "sub" : "add", dst, c);
}

/* PTX ISA 9.7.5.3 converts both factors exactly before one fused operation.
 * Save the first factor outside the two scratch scopes. */
bool
ptx_mixed_fma(FILE *out, const char *op, size_t n, const char *dst,
    const char *a, const char *b, const char *c)
{
#define MATCH(name) (n == sizeof(name) - 1 && !memcmp(op, name, n))
	bool bfloat = MATCH("fma.f32.bf16") || MATCH("fma.rn.f32.bf16");

	if (!bfloat && !MATCH("fma.f32.f16") && !MATCH("fma.rn.f32.f16"))
		return (false);
#undef MATCH
	fputs("{ .reg .b32 %__cn_r; { ", out);
	widen(out, bfloat, a);
	fputs("mov.b32 %__cn_r,%__cn_x; } { ", out);
	widen(out, bfloat, b);
	fprintf(out, "fma.rn.f32 %s,%%__cn_r,%%__cn_x,%s; } }", dst, c);
	return (true);
}

static void
widen_lane(FILE *out, bool bfloat, bool packed, const char *src,
    unsigned offset)
{
	if (packed) {
		fprintf(out, "shr.u32 %%__cn_v,%s,%u;"
		    "cvt.u16.u32 %%__cn_lane,%%__cn_v;", src, offset);
		src = "%__cn_lane";
	}
	widen(out, bfloat, src);
}

/* Products have at most 22 significant bits. For addition and subtraction,
 * operands close enough to affect a half-precision tie fit together in
 * binary32. Round each lane independently before packing the result. */
void
ptx_half_arithmetic(FILE *out, const char *opcode, bool bfloat, bool packed,
    const char *dst, const char *a, const char *b)
{
	enum { MNEMONIC_LENGTH = sizeof("add") - 1 };
	unsigned offset;

	fputs("{ .reg .b32 %__cn_r; .reg .b32 %__cn_v; .reg .b16 %__cn_lane;"
	    ".reg .b32 %__cn_factor;", out);
	for (offset = 0; offset < (packed ? 2 * HALF_BITS : HALF_BITS);
	    offset += HALF_BITS) {
		fputs("{ ", out);
		widen_lane(out, bfloat, packed, a, offset);
		fputs("mov.b32 %__cn_factor,%__cn_x; } { .reg .b32 %__cn_n;", out);
		widen_lane(out, bfloat, packed, b, offset);
		fprintf(out, "%.*s.rn.f32 %%__cn_factor,%%__cn_factor,%%__cn_x;",
		    MNEMONIC_LENGTH, opcode);
		convert_lane(out, "%__cn_factor", bfloat);
		if (offset == 0)
			fputs("mov.b32 %__cn_r,%__cn_x; }", out);
		else
			fprintf(out, "shl.b32 %%__cn_x,%%__cn_x,%u;"
			    "or.b32 %%__cn_r,%%__cn_r,%%__cn_x; }", offset);
	}
	fprintf(out, "%s %s,%%__cn_r; }", packed ? "mov.b32" : "cvt.u16.u32", dst);
}
