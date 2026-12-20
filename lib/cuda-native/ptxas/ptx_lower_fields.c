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
		return (NULL);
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
