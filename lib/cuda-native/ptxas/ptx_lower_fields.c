/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <ctype.h>
#include <inttypes.h>
#include <string.h>

#include "ptx_lower.h"

enum { WORD_BITS = 32, DOUBLE_BITS = 64, TABLE_INPUTS = 3,
    TABLE_ROWS = 1 << TABLE_INPUTS };
struct fields {
	char dst[REGISTER_SIZE], a[REGISTER_SIZE], b[REGISTER_SIZE];
	char c[REGISTER_SIZE], length[REGISTER_SIZE];
};

/* PTX bmsk clamps shift counts at the word width or uses five low bits. */
static void
bit_mask(FILE *out, const struct fields *f, bool wrap)
{
	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y;", out);
	if (wrap)
		fprintf(out, "and.b32 %%__cn_x,%s,%u; and.b32 %%__cn_y,%s,%u;",
		    f->a, WORD_BITS - 1, f->b, WORD_BITS - 1);
	else
		fprintf(out, "mov.b32 %%__cn_x,%s; mov.b32 %%__cn_y,%s;", f->a, f->b);
	fprintf(out, "shl.b32 %%__cn_y,0x%" PRIx32 ",%%__cn_y;"
	    "not.b32 %%__cn_y,%%__cn_y; shl.b32 %s,%%__cn_y,%%__cn_x; }",
	    UINT32_MAX, f->dst);
}

/* PTX bfi uses only the low byte of each count. Shifts past the
 * word boundary discard the excess bits of the inserted field. */
static void
insert(FILE *out, const struct fields *f, unsigned bits)
{
	fprintf(out, "{ .reg .b32 %%__cn_n; .reg .b32 %%__cn_t;"
	    ".reg .b%u %%__cn_x; .reg .b%u %%__cn_y;"
	    "and.b32 %%__cn_n,%s,%u; and.b32 %%__cn_t,%s,%u;",
	    bits, bits, f->c, UINT8_MAX, f->length, UINT8_MAX);
	fprintf(out, "not.b%u %%__cn_x,0; shl.b%u %%__cn_x,%%__cn_x,%%__cn_t;"
	    "not.b%u %%__cn_x,%%__cn_x; shl.b%u %%__cn_x,%%__cn_x,%%__cn_n;"
	    "shl.b%u %%__cn_y,%s,%%__cn_n;", bits, bits, bits, bits, bits, f->a);
	fprintf(out, "xor.b%u %%__cn_y,%%__cn_y,%s; and.b%u %%__cn_y,%%__cn_y,%%__cn_x;"
	    "xor.b%u %s,%%__cn_y,%s; }", bits, f->b, bits, bits, f->dst, f->b);
}

/* PTX lop3 indexes the immediate as (a,b,c), most significant first. */
static void
logic(FILE *out, const struct fields *f, unsigned table)
{
	const char *inputs[TABLE_INPUTS] = { f->a, f->b, f->c };

	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y; .reg .b32 %__cn_t;"
	    "mov.b32 %__cn_x,0;", out);
	for (unsigned row = 0; row < TABLE_ROWS; row++) {
		if (!(table & (1u << row)))
			continue;
		fprintf(out, "mov.b32 %%__cn_y,0x%" PRIx32 ";", UINT32_MAX);
		for (unsigned i = 0; i < TABLE_INPUTS; i++) {
			const char *src = inputs[i];
			if (!(row & (1u << (TABLE_INPUTS - 1 - i)))) {
				fprintf(out, "not.b32 %%__cn_t,%s;", src);
				src = "%__cn_t";
			}
			fprintf(out, "and.b32 %%__cn_y,%%__cn_y,%s;", src);
		}
		fputs("or.b32 %__cn_x,%__cn_x,%__cn_y;", out);
	}
	fprintf(out, "mov.b32 %s,%%__cn_x; }", f->dst);
}

static const char *
table_value(const char *p, const char *end, unsigned *value)
{
	enum { DECIMAL = 10, HEX = 16 };
	unsigned base = DECIMAL;
	const char *start;

	while (p < end && isspace((unsigned char)*p))
		p++;
	if (end - p >= 2 && *p == '0') {
		if (p[1] == 'x' || p[1] == 'X') {
			base = HEX;
			p += 2;
		} else if (isdigit((unsigned char)p[1]))
			return (NULL);
	}
	start = p;
	*value = 0;
	while (p < end && isxdigit((unsigned char)*p)) {
		unsigned digit = isdigit((unsigned char)*p) ? *p - '0' :
		    tolower((unsigned char)*p) - 'a' + DECIMAL;
		if (digit >= base || (*value = *value * base + digit) > UINT8_MAX)
			return (NULL);
		p++;
	}
	if (p == start)
		return (NULL);
	while (p < end && isspace((unsigned char)*p))
		p++;
	return (p < end && *p == ';' ? p + 1 : NULL);
}

enum field_op { MASK_WRAP, MASK_CLAMP, LOGIC, INSERT_WORD, INSERT_DOUBLE, OTHER };

static enum field_op
operation(const char *op, size_t n)
{
	static const char *const names[] = {
		[MASK_WRAP] = "bmsk.wrap.b32", [MASK_CLAMP] = "bmsk.clamp.b32",
		[LOGIC] = "lop3.b32", [INSERT_WORD] = "bfi.b32", [INSERT_DOUBLE] = "bfi.b64"
	};

	for (enum field_op i = MASK_WRAP; i < OTHER; i++)
		if (n == strlen(names[i]) && !memcmp(op, names[i], n))
			return (i);
	return (OTHER);
}

/* PTX bfind. Signed inputs search for the first bit unlike the sign.
 * A count equal to the width yields an all-ones result in both modes. */
static void
find_bit(FILE *out, const struct fields *f, unsigned bits, bool sign, bool shift)
{
	fprintf(out, "{ .reg .b%u %%__cn_x; .reg .b%u %%__cn_y;"
	    "mov.b%u %%__cn_x,%s;", bits, bits, bits, f->a);
	if (sign)
		fprintf(out, "shr.s%u %%__cn_y,%%__cn_x,%u;"
		    "xor.b%u %%__cn_x,%%__cn_x,%%__cn_y;", bits, bits - 1, bits);
	ptx_count_leading(out, bits);
	fprintf(out, "sub.u%u %%__cn_y,%u,%%__cn_x;", bits, bits - 1);
	if (shift)
		fprintf(out, "shr.s%u %%__cn_y,%%__cn_y,%u;"
		    "or.b%u %%__cn_y,%%__cn_y,%%__cn_x;", bits, bits - 1, bits);
	fprintf(out, "%s %s,%%__cn_y; }", bits == WORD_BITS ? "mov.b32" :
	    "cvt.u32.u64", f->dst);
}

/* The complement of the low-bit mask fills the high bits only when
 * the top retained bit was set. A zero width must produce zero. */
static void
extend(FILE *out, const struct fields *f, bool sign, bool wrap)
{
	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y; .reg .b32 %__cn_n;", out);
	if (wrap)
		fprintf(out, "and.b32 %%__cn_n,%s,%u;", f->b, WORD_BITS - 1);
	else
		fprintf(out, "mov.b32 %%__cn_n,%s;", f->b);
	fprintf(out, "shl.b32 %%__cn_x,0x%" PRIx32 ",%%__cn_n;"
	    "not.b32 %%__cn_y,%%__cn_x; and.b32 %%__cn_y,%%__cn_y,%s;", UINT32_MAX, f->a);
	if (sign)
		fprintf(out, "sub.u32 %%__cn_n,%%__cn_n,1;"
		    "shr.u32 %%__cn_n,%%__cn_y,%%__cn_n;"
		    "sub.u32 %%__cn_n,0,%%__cn_n; and.b32 %%__cn_x,%%__cn_x,%%__cn_n;"
		    "or.b32 %%__cn_y,%%__cn_y,%%__cn_x;");
	fprintf(out, "mov.b32 %s,%%__cn_y; }", f->dst);
}

static void
lane_value(FILE *out, const char *dst, const char *src, unsigned offset,
    unsigned width, bool sign)
{
	fprintf(out, "shl.b32 %s,%s,%u; shr.%s32 %s,%s,%u;", dst, src,
	    WORD_BITS - width - offset, sign ? "s" : "u", dst, dst, WORD_BITS - width);
}

/* PTX dp2a pairs the two halfwords with the selected two bytes. */
static void
dot_pair(FILE *out, const struct fields *f, bool high, bool left, bool right)
{
	enum { HALF_BITS = WORD_BITS / 2, BYTE_WIDTH = HALF_BITS / 2 };

	fprintf(out, "{ .reg .b32 %%__cn_x; .reg .b32 %%__cn_y; .reg .b32 %%__cn_t;"
	    "mov.b32 %%__cn_t,%s;", f->c);
	for (unsigned i = 0; i < PAIR; i++) {
		lane_value(out, "%__cn_x", f->a, i * HALF_BITS, HALF_BITS, left);
		lane_value(out, "%__cn_y", f->b, (high ? HALF_BITS : 0) + i * BYTE_WIDTH,
		    BYTE_WIDTH, right);
		fputs("mul.lo.u32 %__cn_x,%__cn_x,%__cn_y;"
		    "add.u32 %__cn_t,%__cn_t,%__cn_x;", out);
	}
	fprintf(out, "mov.b32 %s,%%__cn_t; }", f->dst);
}

/* PTX mul24 and mad24 select either end of a 48-bit product.
 * Widen before multiplying so bits 16 through 47 are available. */
static void
product24(FILE *out, const struct fields *f, bool sign, bool high, bool add)
{
	enum { INPUT_BITS = 24, EXTEND_SHIFT = DOUBLE_BITS - INPUT_BITS,
	    HIGH_SHIFT = INPUT_BITS * PAIR - WORD_BITS };

	fputs("{ .reg .b64 %__cn_x; .reg .b64 %__cn_y; .reg .b32 %__cn_t;", out);
	fprintf(out, "cvt.u64.u32 %%__cn_x,%s; cvt.u64.u32 %%__cn_y,%s;"
	    "shl.b64 %%__cn_x,%%__cn_x,%u; shl.b64 %%__cn_y,%%__cn_y,%u;",
	    f->a, f->b, EXTEND_SHIFT, EXTEND_SHIFT);
	fprintf(out, "shr.%s64 %%__cn_x,%%__cn_x,%u; shr.%s64 %%__cn_y,%%__cn_y,%u;"
	    "mul.lo.u64 %%__cn_x,%%__cn_x,%%__cn_y;",
	    sign ? "s" : "u", EXTEND_SHIFT, sign ? "s" : "u", EXTEND_SHIFT);
	if (high)
		fprintf(out, "shr.u64 %%__cn_x,%%__cn_x,%u;", HIGH_SHIFT);
	fputs("cvt.u32.u64 %__cn_t,%__cn_x;", out);
	if (add)
		fprintf(out, "add.u32 %%__cn_t,%%__cn_t,%s;", f->c);
	fprintf(out, "mov.b32 %s,%%__cn_t; }", f->dst);
}

/* Compute a < b without trusting the sign of an overflowing difference.
 * Negate the modular difference only for lanes where a was smaller. */
static void
distance_sum(FILE *out, const struct fields *f, unsigned bits, bool sign)
{
	fprintf(out, "{ .reg .b%u %%__cn_x; .reg .b%u %%__cn_y; .reg .b%u %%__cn_t;"
	    "sub.u%u %%__cn_x,%s,%s; xor.b%u %%__cn_y,%s,%s;",
	    bits, bits, bits, bits, f->a, f->b, bits, f->a, f->b);
	fprintf(out, "xor.b%u %%__cn_t,%%__cn_x,%s; and.b%u %%__cn_y,%%__cn_y,%%__cn_t;"
	    "xor.b%u %%__cn_y,%%__cn_y,%%__cn_x; shr.s%u %%__cn_y,%%__cn_y,%u;",
	    bits, sign ? f->a : f->b, bits, bits, bits, bits - 1);
	fprintf(out, "xor.b%u %%__cn_x,%%__cn_x,%%__cn_y;"
	    "sub.u%u %%__cn_x,%%__cn_x,%%__cn_y; add.u%u %s,%%__cn_x,%s; }",
	    bits, bits, bits, f->dst, f->c);
}

enum integer_action { FIND_BIT, EXTEND, DOT_PAIR, MULTIPLY, ACCUMULATE, DISTANCE };
static const struct integer_form {
	const char *name;
	enum integer_action action;
	bool sign, shift, wide, wrap, high, right;
	unsigned bits;
} integers[] = {
#define FIND(type, signed_input, double_word) \
	{ .name = "bfind." type, .action = FIND_BIT, .sign = signed_input, .wide = double_word }, \
	{ .name = "bfind.shiftamt." type, .action = FIND_BIT, .sign = signed_input, \
	    .wide = double_word, .shift = true }
	FIND("s32", true, false), FIND("u32", false, false),
	FIND("s64", true, true), FIND("u64", false, true),
#undef FIND
	{ .name = "szext.clamp.u32", .action = EXTEND },
	{ .name = "szext.clamp.s32", .action = EXTEND, .sign = true },
	{ .name = "szext.wrap.u32", .action = EXTEND, .wrap = true },
	{ .name = "szext.wrap.s32", .action = EXTEND, .wrap = true, .sign = true },
#define DOT(types, left_signed, right_signed) \
	{ .name = "dp2a.lo." types, .action = DOT_PAIR, .sign = left_signed, .right = right_signed }, \
	{ .name = "dp2a.hi." types, .action = DOT_PAIR, .sign = left_signed, \
	    .right = right_signed, .high = true }
	DOT("s32.s32", true, true), DOT("s32.u32", true, false),
	DOT("u32.s32", false, true), DOT("u32.u32", false, false),
#undef DOT
#define PRODUCT(mnemonic, op, type, signed_input) \
	{ .name = mnemonic ".lo." type, .action = op, .sign = signed_input }, \
	{ .name = mnemonic ".hi." type, .action = op, .sign = signed_input, .high = true }
	PRODUCT("mul24", MULTIPLY, "s32", true), PRODUCT("mul24", MULTIPLY, "u32", false),
	PRODUCT("mad24", ACCUMULATE, "s32", true), PRODUCT("mad24", ACCUMULATE, "u32", false),
#undef PRODUCT
#define DIST(width) \
	{ .name = "sad.s" #width, .action = DISTANCE, .bits = width, .sign = true }, \
	{ .name = "sad.u" #width, .action = DISTANCE, .bits = width }
	DIST(16), DIST(32), DIST(64)
#undef DIST
};

static const char *
integer_operands(const char *p, const char *end, enum integer_action action,
    struct fields *f)
{
	bool two = action == EXTEND || action == MULTIPLY;

	p = ptx_register(p, end, f->dst, ',');
	p = ptx_register(p, end, f->a, action == FIND_BIT ? ';' : ',');
	if (action == FIND_BIT)
		return (p);
	p = ptx_register(p, end, f->b, two ? ';' : ',');
	return (two ? p : ptx_register(p, end, f->c, ';'));
}

static const char *
integer_form(FILE *out, const char *op, size_t n, const char *p, const char *end)
{
	struct fields f;

	for (size_t i = 0; i < sizeof(integers) / sizeof(integers[0]); i++) {
		const struct integer_form *form = &integers[i];
		if (strlen(form->name) != n || memcmp(op, form->name, n))
			continue;
		p = integer_operands(p, end, form->action, &f);
		if (!p)
			return (NULL);
		switch (form->action) {
		case DISTANCE:
			distance_sum(out, &f, form->bits, form->sign);
			break;
		case MULTIPLY:
		case ACCUMULATE:
			product24(out, &f, form->sign, form->high, form->action == ACCUMULATE);
			break;
		case FIND_BIT:
			find_bit(out, &f, form->wide ? DOUBLE_BITS : WORD_BITS, form->sign, form->shift);
			break;
		case EXTEND:
			extend(out, &f, form->sign, form->wrap);
			break;
		case DOT_PAIR:
			dot_pair(out, &f, form->high, form->sign, form->right);
			break;
		}
		return (p);
	}
	return (NULL);
}

const char *
ptx_fields(FILE *out, const char *p, const char *end)
{
	struct fields f;
	unsigned table;
	const char *op = p;
	while (p < end && !isspace((unsigned char)*p))
		p++;
	enum field_op kind = operation(op, p - op);
	bool mask = kind == MASK_WRAP || kind == MASK_CLAMP;

	if (kind == OTHER)
		return (integer_form(out, op, p - op, p, end));
	p = ptx_register(p, end, f.dst, ',');
	p = ptx_register(p, end, f.a, ',');
	p = ptx_register(p, end, f.b, mask ? ';' : ',');
	if (!p)
		return (NULL);
	if (mask) {
		bit_mask(out, &f, kind == MASK_WRAP);
		return (p);
	}
	p = ptx_register(p, end, f.c, ',');
	if (!p)
		return (NULL);
	if (kind == LOGIC) {
		p = table_value(p, end, &table);
		if (p)
			logic(out, &f, table);
	} else {
		p = ptx_register(p, end, f.length, ';');
		if (p)
			insert(out, &f, kind == INSERT_DOUBLE ? DOUBLE_BITS : WORD_BITS);
	}
	return (p);
}
