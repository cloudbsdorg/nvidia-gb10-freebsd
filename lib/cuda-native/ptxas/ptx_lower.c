/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Expand scalar PTX into the integer subset of the native helper. Keep
 * original PTX in the cubin and leave diagnostics to the helper.
 */
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ptx_lower.h"

enum operation { LANE, HALF_NEG, HALF_ABS, ABS, POPC, CLZ, BREV, COPYSIGN };
enum width { HALF = 16, WORD = 32, DOUBLE_WORD = 64 };
struct instruction {
	const char *opcode;
	enum operation op;
	enum width bits;
};

#define UNARY(name, operation, type, width) \
	{ .opcode = name "." type, .op = operation, .bits = width }
#define BOTH(name, op, type) \
	UNARY(name, op, type "32", WORD), \
	UNARY(name, op, type "64", DOUBLE_WORD)
#define HALF_FORMS(name, op) \
	UNARY(name, op, "f16", HALF), UNARY(name, op, "bf16", HALF), \
	UNARY(name, op, "f16x2", WORD), UNARY(name, op, "bf16x2", WORD)
static const struct instruction instructions[] = {
	HALF_FORMS("neg", HALF_NEG),
	HALF_FORMS("abs", HALF_ABS),
	UNARY("mov", LANE, "u32", WORD),
	UNARY("abs", ABS, "s16", HALF),
	BOTH("abs", ABS, "s"),
	BOTH("popc", POPC, "b"),
	BOTH("clz", CLZ, "b"),
	BOTH("brev", BREV, "b"),
	BOTH("copysign", COPYSIGN, "f")
};

/* Each stage merges adjacent groups of n bits. For brev, swap the
 * groups instead. For clz, first fill every bit below the leading one
 * and count the remaining zeros. */
static void
groups(FILE *out, enum operation op, unsigned bits)
{
	uint64_t all = bits == WORD ? UINT32_MAX : UINT64_MAX;
	unsigned n;

	if (op == CLZ) {
		for (n = 1; n < bits; n *= 2)
			fprintf(out, "shr.u%u %%__cn_y,%%__cn_x,%u;"
			    "or.b%u %%__cn_x,%%__cn_x,%%__cn_y;", bits, n, bits);
		fprintf(out, "not.b%u %%__cn_x,%%__cn_x;", bits);
	}
	for (n = 1; n < bits; n *= 2) {
		/* Alternating runs of n zeros and n ones. */
		unsigned long long mask = all / ((UINT64_C(1) << n) + 1);

		fprintf(out, "shr.u%u %%__cn_y,%%__cn_x,%u;"
		    "and.b%u %%__cn_y,%%__cn_y,0x%llx;"
		    "and.b%u %%__cn_x,%%__cn_x,0x%llx;",
		    bits, n, bits, mask, bits, mask);
		if (op == BREV)
			fprintf(out, "shl.b%u %%__cn_x,%%__cn_x,%u;"
			    "or.b%u %%__cn_x,%%__cn_x,%%__cn_y;", bits, n, bits);
		else
			fprintf(out, "add.u%u %%__cn_x,%%__cn_x,%%__cn_y;", bits);
	}
}

static void
emit(FILE *out, const struct instruction *ins, const char *dst,
    const char *src, const char *magnitude)
{
	unsigned bits = ins->bits;
	unsigned long long sign = UINT64_C(1) << (bits - 1);

	fprintf(out, "{ .reg .b%u %%__cn_x; .reg .b%u %%__cn_y;"
	    "mov.b%u %%__cn_x,%s;", bits, bits, bits, src);
	switch (ins->op) {
	case HALF_NEG:
	case HALF_ABS:
		/* Both encodings keep the sign in the high bit of each lane. */
		if (bits == WORD)
			sign |= sign >> HALF;
		if (ins->op == HALF_ABS)
			sign ^= (UINT64_C(1) << bits) - 1;
		fprintf(out, "%s.b%u %%__cn_x,%%__cn_x,0x%llx;",
		    ins->op == HALF_ABS ? "and" : "xor", bits, sign);
		break;
	case ABS:
		/* Two's complement also preserves the most negative value. */
		fprintf(out, "shr.s%u %%__cn_y,%%__cn_x,%u;"
		    "xor.b%u %%__cn_x,%%__cn_x,%%__cn_y;"
		    "sub.u%u %%__cn_x,%%__cn_x,%%__cn_y;",
		    bits, bits - 1, bits, bits);
		break;
	case COPYSIGN:
		fprintf(out, "and.b%u %%__cn_x,%%__cn_x,0x%llx;"
		    "and.b%u %%__cn_y,%s,0x%llx;"
		    "or.b%u %%__cn_x,%%__cn_x,%%__cn_y;",
		    bits, sign, bits, magnitude, sign - 1, bits);
		break;
	default:
		groups(out, ins->op, bits);
		break;
	}
	if (bits == DOUBLE_WORD && (ins->op == POPC || ins->op == CLZ))
		fprintf(out, "cvt.u32.u64 %s,%%__cn_x; }", dst);
	else
		fprintf(out, "mov.b%u %s,%%__cn_x; }", bits, dst);
}

static const char *
space(const char *p, const char *end)
{
	while (p < end && isspace((unsigned char)*p))
		p++;
	return (p);
}

/* Only simple register operands. Expressions and malformed instructions
 * pass through intact for the compiler to diagnose. */
#define REGISTER_SIZE 256
static const char *
operand(const char *p, const char *end, char *name, char delimiter)
{
	const char *start = space(p, end);
	size_t size;

	p = start;
	if (p == end || *p++ != '%')
		return (NULL);
	while (p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '$'))
		p++;
	size = p - start;
	if (size <= 1 || size >= REGISTER_SIZE)
		return (NULL);
	memcpy(name, start, size);
	name[size] = 0;
	p = space(p, end);
	return (p < end && *p == delimiter ? p + 1 : NULL);
}

static bool
temporary(const char *reg)
{
	return (!strcmp(reg, "%__cn_x") || !strcmp(reg, "%__cn_y") ||
	    !strcmp(reg, "%__cn_n") || !strcmp(reg, "%__cn_t"));
}

/* PTX ISA, special registers. Threads in a CTA are grouped into
 * warps in x-major linear order, including the final partial warp. */
#define PTX_WARP_SIZE 32
static bool
lane(FILE *out, const char *dst, const char *src)
{
	bool id = strcmp(src, "%laneid") == 0;
	bool lt = strcmp(src, "%lanemask_lt") == 0;

	if (!id && !lt && strcmp(src, "%lanemask_eq") != 0)
		return (false);
	fprintf(out, "{ .reg .b32 %%__cn_x; .reg .b32 %%__cn_y;"
	    "mov.u32 %%__cn_x,%%tid.z; mov.u32 %%__cn_y,%%ntid.y;"
	    "mul.lo.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "mov.u32 %%__cn_y,%%tid.y; add.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "mov.u32 %%__cn_y,%%ntid.x; mul.lo.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "mov.u32 %%__cn_y,%%tid.x; add.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "and.b32 %%__cn_x,%%__cn_x,%u;", PTX_WARP_SIZE - 1);
	if (!id)
		fputs("shl.b32 %__cn_x,1,%__cn_x;", out);
	if (lt)
		fputs("sub.u32 %__cn_x,%__cn_x,1;", out);
	fprintf(out, "mov.b32 %s,%%__cn_x; }", dst);
	return (true);
}

/* The low and high words form a single unsigned double word. PTX shf
 * selects the high result for a left shift and the low for a right shift. */
static const char *
funnel(FILE *out, const char *p, const char *end)
{
	static const char *const forms[] = {
		"shf.l.wrap.b32", "shf.r.wrap.b32",
		"shf.l.clamp.b32", "shf.r.clamp.b32"
	};
	char dst[REGISTER_SIZE], lo[REGISTER_SIZE], hi[REGISTER_SIZE], count[REGISTER_SIZE];
	size_t i, n;
	bool left, wrap;

	for (i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
		n = strlen(forms[i]);
		if ((size_t)(end - p) > n && !memcmp(p, forms[i], n) &&
		    isspace((unsigned char)p[n]))
			break;
	}
	if (i == sizeof(forms) / sizeof(forms[0]))
		return (NULL);
	left = strstr(forms[i], ".l.") != NULL;
	wrap = strstr(forms[i], ".wrap.") != NULL;
	p = operand(p + n, end, dst, ',');
	if (p != NULL)
		p = operand(p, end, lo, ',');
	if (p != NULL)
		p = operand(p, end, hi, ',');
	if (p != NULL)
		p = operand(p, end, count, ';');
	if (!p || temporary(dst) || temporary(lo) || temporary(hi) || temporary(count))
		return (NULL);
	fputs("{ .reg .b64 %__cn_x; .reg .b64 %__cn_y; .reg .b32 %__cn_n;", out);
	if (wrap)
		fprintf(out, "and.b32 %%__cn_n,%s,%u;", count, WORD - 1);
	else {
		/* Negating the high bits yields a negative word exactly when
		 * count >= WORD. Select WORD in that case by masked XOR. */
		enum { WORD_LOG2 = 5 };
		fprintf(out, ".reg .b32 %%__cn_t; shr.u32 %%__cn_n,%s,%u;"
		    "sub.u32 %%__cn_n,0,%%__cn_n; shr.s32 %%__cn_n,%%__cn_n,%u;"
		    "xor.b32 %%__cn_t,%s,%u; and.b32 %%__cn_n,%%__cn_n,%%__cn_t;"
		    "xor.b32 %%__cn_n,%%__cn_n,%s;", count, WORD_LOG2, WORD - 1,
		    count, WORD, count);
	}
	fprintf(out, "cvt.u64.u32 %%__cn_x,%s; cvt.u64.u32 %%__cn_y,%s;"
	    "shl.b64 %%__cn_y,%%__cn_y,%u; or.b64 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "%s %%__cn_x,%%__cn_x,%%__cn_n;",
	    lo, hi, WORD, left ? "shl.b64" : "shr.u64");
	if (left)
		fprintf(out, "shr.u64 %%__cn_x,%%__cn_x,%u;", WORD);
	fprintf(out, "cvt.u32.u64 %s,%%__cn_x; }", dst);
	return (p);
}

static const char *
expand(FILE *out, const char *p, const char *end)
{
	char dst[REGISTER_SIZE], src[REGISTER_SIZE], mag[REGISTER_SIZE] = {0};
	size_t i;

	if (*p == 's')
		return (funnel(out, p, end));
	for (i = 0; i < sizeof(instructions) / sizeof(instructions[0]); i++) {
		const struct instruction *ins = &instructions[i];
		size_t n = strlen(ins->opcode);

		if ((size_t)(end - p) <= n || memcmp(p, ins->opcode, n) ||
		    !isspace((unsigned char)p[n]))
			continue;
		p = operand(p + n, end, dst, ',');
		if (p != NULL)
			p = operand(p, end, src, ins->op == COPYSIGN ? ',' : ';');
		if (p != NULL && ins->op == COPYSIGN)
			p = operand(p, end, mag, ';');
		/* Scoped temporaries shadow only operands of this expansion. */
		if (p != NULL && (temporary(dst) || temporary(src) || temporary(mag)))
			return (NULL);
		if (p != NULL && ins->op == LANE)
			return (lane(out, dst, src) ? p : NULL);
		if (p != NULL)
			emit(out, ins, dst, src, mag);
		return (p);
	}
	return (NULL);
}

/* Advance over a quoted string or comment without matching its contents. */
static const char *
skip(const char *p, const char *end)
{
	if (*p == '"') {
		while (++p < end) {
			if (*p == '"')
				return (p + 1);
			if (*p == '\\' && p + 1 < end)
				p++;
		}
	} else if (p + 1 < end && p[1] == '/') {
		while (p < end && *p != '\n')
			p++;
	} else if (p + 1 < end && p[1] == '*') {
		p += 2;
		while (end - p >= 2 && !(p[0] == '*' && p[1] == '/'))
			p++;
		return (end - p >= 2 ? p + 2 : end);
	} else
		p++;
	return (p);
}

static bool
source_directive(const char *p, const char *end)
{
	static const char *const names[] = { ".file", ".loc" };
	size_t i, length;

	if (*p != '.')
		return (false);
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		length = strlen(names[i]);
		if ((size_t)(end - p) > length && !memcmp(p, names[i], length) &&
		    isspace((unsigned char)p[length]))
			return (true);
	}
	return (false);
}

static bool
statement_boundary(char ch)
{
	return (ch == '{' || ch == '}' || ch == ';' || ch == ':');
}

char *
ptx_lower(const char *text, size_t len, size_t *size)
{
	const char *p = text, *end = text + len, *start = text, *next;
	char *data = NULL;
	FILE *out = open_memstream(&data, size);
	bool boundary = false, failed;

	if (out == NULL)
		return (NULL);
	while (p < end) {
		if (*p == '/' || *p == '"') {
			if (*p == '"')
				boundary = false;
			p = skip(p, end);
			continue;
		}
		if (boundary && source_directive(p, end)) {
			/* Source directives end at the newline, without a semicolon. */
			while (p < end && *p != '\n')
				p++;
			continue;
		}
		if (boundary && isalpha((unsigned char)*p)) {
			fwrite(start, 1, p - start, out);
			start = p;
			next = expand(out, p, end);
			if (next != NULL) {
				while (p < next)
					if (*p++ == '\n')
						fputc('\n', out);
				start = next;
				continue;
			}
		}
		if (!isspace((unsigned char)*p))
			boundary = statement_boundary(*p);
		p++;
	}
	fwrite(start, 1, end - start, out);
	failed = ferror(out);
	if (fclose(out) != 0 || failed) {
		free(data);
		return (NULL);
	}
	return (data);
}
