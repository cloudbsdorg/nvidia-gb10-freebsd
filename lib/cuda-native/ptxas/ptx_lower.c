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

enum operation { MIX_ADD, MIX_SUB, LANE, TRANSPOSE, PACK, PACK_FP8, UNPACK_FP8, TF32,
    HALF_MIN, HALF_MAX, HALF_NEG, HALF_ABS,
    ABS, POPC, CLZ, BREV, COPYSIGN };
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
	UNARY("add.f32", MIX_ADD, "f16", WORD),
	UNARY("add.f32", MIX_ADD, "bf16", WORD),
	UNARY("sub.f32", MIX_SUB, "f16", WORD),
	UNARY("sub.f32", MIX_SUB, "bf16", WORD),
	UNARY("cvt.rn.satfinite.e4m3x2", PACK_FP8, "f32", HALF),
	UNARY("cvt.rn.satfinite.e5m2x2", PACK_FP8, "f32", HALF),
	UNARY("cvt.rn.f16x2", UNPACK_FP8, "e4m3x2", WORD),
	UNARY("cvt.rn.f16x2", UNPACK_FP8, "e5m2x2", WORD),
	UNARY("cvt.rn.f16x2", PACK, "f32", WORD),
	UNARY("cvt.rn.bf16x2", PACK, "f32", WORD),
	UNARY("cvt.rna.tf32", TF32, "f32", WORD),
	HALF_FORMS("min", HALF_MIN),
	HALF_FORMS("max", HALF_MAX),
	HALF_FORMS("neg", HALF_NEG),
	HALF_FORMS("abs", HALF_ABS),
	UNARY("movmatrix.sync.aligned.m8n8.trans", TRANSPOSE, "b16", WORD),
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
	return (!strcmp(reg, "%__cn_ptr") || !strcmp(reg, "%__cn_v") || !strcmp(reg, "%__cn_vaddr") ||
	    !strcmp(reg, "%__cn_m") || !strcmp(reg, "%__cn_x") || !strcmp(reg, "%__cn_y") ||
	    !strcmp(reg, "%__cn_n") || !strcmp(reg, "%__cn_t") ||
	    !strcmp(reg, "%__cn_r") || !strcmp(reg, "%__cn_s"));
}

static void
emit_funnel(FILE *out, const char *dst, const char *lo, const char *hi,
    const char *count, bool left, bool wrap)
{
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
}

/* The low and high words form a single unsigned double word. PTX shf
 * selects the high result for a left shift and the low for a right shift. */
static const char *
ternary(FILE *out, const char *p, const char *end)
{
	const char *op = p;
	char dst[REGISTER_SIZE], lo[REGISTER_SIZE], hi[REGISTER_SIZE], count[REGISTER_SIZE];
	bool left, wrap;
	size_t n = 0;

	while (p + n < end && !isspace((unsigned char)p[n]))
		n++;
	p = operand(p + n, end, dst, ',');
	if (p != NULL)
		p = operand(p, end, lo, ',');
	if (p != NULL)
		p = operand(p, end, hi, ',');
	if (p != NULL)
		p = operand(p, end, count, ';');
	if (!p || temporary(dst) || temporary(lo) || temporary(hi) || temporary(count))
		return (NULL);
	if (*op == 'f')
		return (ptx_mixed_fma(out, op, n, dst, lo, hi, count) ? p : NULL);
	if (*op == 'p')
		return (ptx_permute(out, op, n, dst, lo, hi, count) ? p : NULL);
#define MATCH(name) (n == sizeof(name) - 1 && !memcmp(op, name, n))
	left = MATCH("shf.l.wrap.b32") || MATCH("shf.l.clamp.b32");
	wrap = MATCH("shf.l.wrap.b32") || MATCH("shf.r.wrap.b32");
	if (!left && !wrap && !MATCH("shf.r.clamp.b32"))
		return (NULL);
#undef MATCH
	emit_funnel(out, dst, lo, hi, count, left, wrap);
	return (p);
}

/* Scalarize only unqualified global accesses with register addresses. */
enum { PAIR = 2, QUAD = 4, BYTE_BITS = 8 };
struct vector_access {
	bool load;
	unsigned count, stride;
	char address[REGISTER_SIZE], reg[QUAD][REGISTER_SIZE];
	const char *kind;
};
static const char *
punctuation(const char *p, const char *end, char expected)
{
	if (p == NULL)
		return (NULL);
	p = space(p, end);
	return (p < end && *p == expected ? p + 1 : NULL);
}
static const char *
vector_regs(const char *p, const char *end, struct vector_access *v)
{
	unsigned i, j;

	p = punctuation(p, end, '{');
	for (i = 0; i < v->count && p != NULL; i++) {
		p = operand(p, end, v->reg[i], i + 1 == v->count ? '}' : ',');
		if (p == NULL || !v->load)
			continue;
		for (j = 0; j < i; j++)
			if (!strcmp(v->reg[j], v->reg[i]))
				return (NULL);
	}
	return (p);
}
static const char *
vector_operands(const char *p, const char *end, struct vector_access *v)
{
	unsigned i;

	if (v->load)
		p = punctuation(vector_regs(p, end, v), end, ',');
	p = punctuation(p, end, '[');
	if (p == NULL)
		return (NULL);
	p = operand(p, end, v->address, ']');
	if (p == NULL)
		return (NULL);
	if (v->load) {
		for (i = 0; i < v->count; i++)
			if (!strcmp(v->reg[i], v->address))
				return (NULL);
	} else
		p = vector_regs(punctuation(p, end, ','), end, v);
	return (punctuation(p, end, ';'));
}
static const char *
matrix_store(FILE *out, const char *p, const char *end)
{
	static const char prefix[] = "stmatrix.sync.aligned.m8n8.x";
	static const char suffix[] = ".shared.b16";
	static const char trans[] = ".trans";
	struct vector_access v = { .load = false };
	bool transposed;
	unsigned i;

	if ((size_t)(end - p) < sizeof(prefix) || memcmp(p, prefix, sizeof(prefix) - 1))
		return (NULL);
	p += sizeof(prefix) - 1;
	switch (*p++) {
	case '1': v.count = 1; break;
	case '2': v.count = PAIR; break;
	case '4': v.count = QUAD; break;
	default: return (NULL);
	}
	transposed = (size_t)(end - p) >= sizeof(trans) - 1 &&
	    !memcmp(p, trans, sizeof(trans) - 1);
	if (transposed)
		p += sizeof(trans) - 1;
	if ((size_t)(end - p) < sizeof(suffix) || memcmp(p, suffix, sizeof(suffix) - 1) ||
	    !isspace((unsigned char)p[sizeof(suffix) - 1]))
		return (NULL);
	p = vector_operands(p + sizeof(suffix) - 1, end, &v);
	if (p == NULL || temporary(v.address))
		return (NULL);
	for (i = 0; i < v.count; i++)
		if (temporary(v.reg[i]))
			return (NULL);
	for (i = 0; i < v.count; i++)
		ptx_store_fragment(out, i, transposed, v.address, v.reg[i]);
	return (p);
}

static const char *
vector_memory(FILE *out, const char *p, const char *end)
{
	static const char load[] = "ld.global.v", store[] = "st.global.v";
	static const char *const kinds[] = { "b32", "b64", "f32" };
	struct vector_access v;
	size_t i, prefix = sizeof(load) - 1, suffix = sizeof("2.b32") - 1;

	if ((size_t)(end - p) <= prefix + suffix)
		return (NULL);
	v.load = !memcmp(p, load, prefix);
	if (!v.load && memcmp(p, store, prefix))
		return (NULL);
	p += prefix;
	if (*p != '2' && *p != '4')
		return (NULL);
	v.count = *p++ == '2' ? PAIR : QUAD;
	if (*p++ != '.' || !isspace((unsigned char)p[sizeof("b32") - 1]))
		return (NULL);
	for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
		if (!memcmp(p, kinds[i], strlen(kinds[i])))
			break;
	if (i == sizeof(kinds) / sizeof(kinds[0]))
		return (NULL);
	v.kind = kinds[i];
	v.stride = (!strcmp(v.kind, "b64") ? DOUBLE_WORD : WORD) / BYTE_BITS;
	p = vector_operands(p + strlen(v.kind), end, &v);
	if (p == NULL)
		return (NULL);
	for (i = 0; i < v.count; i++) {
		if (v.load)
			fprintf(out, "ld.global.%s %s,[%s", v.kind, v.reg[i], v.address);
		else
			fprintf(out, "st.global.%s [%s", v.kind, v.address);
		if (i)
			fprintf(out, "+%zu", i * v.stride);
		if (v.load)
			fputs("];", out);
		else
			fprintf(out, "],%s;", v.reg[i]);
	}
	return (p);
}

/* Cache hints are optional. The native driver serializes launches
 * (cuda_launch_ex.c), so both grid dependency conditions already hold. */
static const char *
advice(const char *p, const char *end)
{
	static const char *const hints[] = {
		"prefetch.L1", "prefetch.L2", "prefetch.global.L1",
		"prefetch.global.L2", "prefetch.local.L1", "prefetch.local.L2",
		"prefetchu.L1", "applypriority.global.L2::evict_normal",
		"griddepcontrol.wait", "griddepcontrol.launch_dependents"
	};
	/* PTX applypriority requires exactly one 128-byte cache line. */
	static const char line_size[] = "128";
	char reg[REGISTER_SIZE];
	size_t i, n;

	for (i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
		n = strlen(hints[i]);
		if ((size_t)(end - p) <= n || memcmp(p, hints[i], n))
			continue;
		if (*p == 'g')
			return (punctuation(p + n, end, ';'));
		bool priority = *p == 'a';
		p = punctuation(p + n, end, '[');
		if (p == NULL)
			return (NULL);
		p = operand(p, end, reg, ']');
		if (!priority)
			return (punctuation(p, end, ';'));
		p = punctuation(p, end, ',');
		if (p == NULL)
			return (NULL);
		p = space(p, end);
		n = sizeof(line_size) - 1;
		if ((size_t)(end - p) <= n || memcmp(p, line_size, n))
			return (NULL);
		return (punctuation(p + n, end, ';'));
	}
	return (NULL);
}

static void
emit_registers(FILE *out, const struct instruction *ins, const char *dst,
    const char *src, const char *other)
{
	bool bfloat = strstr(ins->opcode, ".bf16") != NULL;

	switch (ins->op) {
	case MIX_ADD:
	case MIX_SUB:
		ptx_mixed(out, ins->op == MIX_SUB, bfloat, dst, src, other);
		break;
	case TRANSPOSE:
		ptx_transpose(out, dst, src);
		break;
	case PACK_FP8:
	case UNPACK_FP8:
		ptx_fp8(out, strstr(ins->opcode, ".e4m3") != NULL,
		    ins->op == PACK_FP8, dst, src, other);
		break;
	case PACK:
		ptx_pack(out, bfloat, dst, src, other);
		break;
	case TF32:
		ptx_tf32(out, dst, src);
		break;
	case HALF_MIN:
	case HALF_MAX:
		ptx_extreme(out, ins->op == HALF_MAX, bfloat,
		    ins->bits == WORD, dst, src, other);
		break;
	default:
		emit(out, ins, dst, src, other);
	}
}

static bool
binary_operation(enum operation op)
{
	return (op == MIX_ADD || op == MIX_SUB || op == HALF_MIN ||
	    op == HALF_MAX || op == COPYSIGN || op == PACK || op == PACK_FP8);
}

static const char *
scalar(FILE *out, const char *p, const char *end)
{
	char dst[REGISTER_SIZE], src[REGISTER_SIZE], mag[REGISTER_SIZE] = {0};
	size_t i;

	for (i = 0; i < sizeof(instructions) / sizeof(instructions[0]); i++) {
		const struct instruction *ins = &instructions[i];
		size_t n = strlen(ins->opcode);
		bool binary = binary_operation(ins->op);

		if ((size_t)(end - p) <= n || memcmp(p, ins->opcode, n) ||
		    !isspace((unsigned char)p[n]))
			continue;
		p = operand(p + n, end, dst, ',');
		if (p != NULL)
			p = operand(p, end, src, binary ? ',' : ';');
		if (p != NULL && binary)
			p = operand(p, end, mag, ';');
		/* Scoped temporaries shadow only operands of this expansion. */
		if (p == NULL || temporary(dst) || temporary(src) || temporary(mag))
			return (NULL);
		if (ins->op == LANE)
			return (ptx_lane(out, dst, src) ? p : NULL);
		emit_registers(out, ins, dst, src, mag);
		return (p);
	}
	return (NULL);
}

const char *
ptx_expand(FILE *out, const char *p, const char *end)
{
	const char *next = advice(p, end);
	if (next != NULL)
		return (next);
	if (end - p >= (ptrdiff_t)(sizeof("stm") - 1) &&
	    !memcmp(p, "stm", sizeof("stm") - 1))
		return (matrix_store(out, p, end));
	if (*p == 'l' || (*p == 's' && end - p > 1 && p[1] == 't'))
		return (vector_memory(out, p, end));
	if ((size_t)(end - p) >= sizeof("shf.") - 1 &&
	    (!memcmp(p, "shf.", sizeof("shf.") - 1) ||
	    !memcmp(p, "prmt", sizeof("prmt") - 1) ||
	    !memcmp(p, "fma.", sizeof("fma.") - 1)))
		return (ternary(out, p, end));
	return (scalar(out, p, end));
}
