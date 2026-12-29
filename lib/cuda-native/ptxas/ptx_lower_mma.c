/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Warp matrix multiply-accumulate forms the native helper has no tensor
 * operation for: BF16, TF32, FP8, the kind::f8f6f4 types and the block
 * scaled kinds of sm_120a (PTX ISA 9.7.16.3, 9.7.16.5.6 to 9.7.16.5.11 and
 * 9.7.16.5.14).  Each lane computes its own four accumulator elements in
 * binary32 fused multiply-adds from operands it gathers with shuffles.
 *
 * In every layout handled here the four lanes of a quad hold the whole of
 * a row of A and of a column of B, and lane s of a quad holds the same set
 * of k indices of A and B.  Register j of A belongs to row groupID + 8 * (j
 * & 1) and its element e is local k slot (j >> 1) * per + e; register j of
 * B holds local k slot j * per + e, where per is the number of elements in
 * a register.  The k index of a slot is (slot / per) * K / 2 + s * per +
 * slot % per.
 */
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ptx_lower.h"

#define PTX_WARP_SIZE 32
#define QUAD 4
/* Columns n and n + 1 of B start at lane 8 * (n / 2): two quads. */
#define QUAD_PAIR_SHIFT 3
#define ACCUMULATORS 4
#define MAX_A_REGS 4
#define MAX_B_REGS 2
#define MAX_CHUNKS 4
#define OPERAND_SIZE 256
#define WORD_BITS 32
#define HALF_BITS 16
#define BYTE_BITS 8
#define SINGLE_BIAS 127
#define SINGLE_FRACTION 23
#define SINGLE_INFINITY 0x7f800000u
#define SINGLE_QUIET 0x00400000u
/* bf16 is the high half of binary32; tf32 keeps the top 19 bits. */
#define BF16_SHIFT HALF_BITS
#define TF32_MASK 0xffffe000u
#define UE8M0_NAN 0xffu
/*
 * Figure 46 of the PTX ISA draws the M dimension upward, as figure 47 draws
 * N leftward: of the thread pair that thread-id-a selects, thread
 * 2 * thread-id-a + 1 holds the scales of rows 0 to 7 (groupID) and thread
 * 2 * thread-id-a those of rows 8 to 15.  Pending a device check on sm_121.
 */
#define SCALE_A_FIRST_ROWS_THREAD 1
#define SCALE_A_LAST_ROWS_THREAD 0
/* kind::f8f6f4 bytes hold E2M1 in bits 2 to 5 (PTX ISA 9.7.16.5.14). */
#define E2M1_BYTE_PADDING 2

enum element { BF16, TF32, E4M3, E5M2, E3M2, E2M3, E2M1, UE8M0, UE4M3,
    ELEMENTS };

/* Small float formats: exponent and mantissa bits, bias, sign and the
 * first magnitude code that is infinity or NaN (0: every code is finite). */
static const struct small_float {
	const char *name;
	unsigned exponent, mantissa, bias;
	bool sign;
	unsigned special;
} formats[ELEMENTS] = {
	[BF16] = { "bf16", 0, 0, 0, false, 0 },
	[TF32] = { "tf32", 0, 0, 0, false, 0 },
	[E4M3] = { "e4m3", 4, 3, 7, true, 0x7f },
	[E5M2] = { "e5m2", 5, 2, 15, true, 0x7c },
	[E3M2] = { "e3m2", 3, 2, 3, true, 0 },
	[E2M3] = { "e2m3", 2, 3, 1, true, 0 },
	[E2M1] = { "e2m1", 2, 1, 1, true, 0 },
	[UE8M0] = { "ue8m0", 0, 0, 0, false, 0 },
	[UE4M3] = { "ue4m3", 4, 3, 7, false, 0x7f },
};

enum kind { PLAIN, F8F6F4, MXF8F6F4, MXF4, MXF4NVF4 };

struct mma {
	unsigned k, a_regs, b_regs, per, container, chunks;
	enum kind kind;
	enum element a, b, scale;
	unsigned byte_a, thread_a, byte_b, thread_b;
	char d[ACCUMULATORS][OPERAND_SIZE], c[ACCUMULATORS][OPERAND_SIZE];
	char ra[MAX_A_REGS][OPERAND_SIZE], rb[MAX_B_REGS][OPERAND_SIZE];
	char sa[OPERAND_SIZE], sb[OPERAND_SIZE];
};

static const char *
blank(const char *p, const char *end)
{
	while (p < end && isspace((unsigned char)*p))
		p++;
	return (p);
}

static const char *
expect(const char *p, const char *end, char ch)
{
	if (p == NULL)
		return (NULL);
	p = blank(p, end);
	return (p < end && *p == ch ? p + 1 : NULL);
}

/* A plain register that is not one of the scoped temporaries. */
static const char *
reg(const char *p, const char *end, char *name)
{
	static const char reserved[] = "%__cn_";
	const char *start;
	size_t n;

	if (p == NULL)
		return (NULL);
	p = start = blank(p, end);
	if (p == end || *p++ != '%')
		return (NULL);
	while (p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '$'))
		p++;
	n = p - start;
	if (n <= 1 || n >= OPERAND_SIZE ||
	    (n >= sizeof(reserved) - 1 && !memcmp(start, reserved, sizeof(reserved) - 1)))
		return (NULL);
	memcpy(name, start, n);
	name[n] = 0;
	return (p);
}

static const char *
vector(const char *p, const char *end, char (*names)[OPERAND_SIZE], unsigned n)
{
	unsigned i;

	p = expect(p, end, '{');
	for (i = 0; i < n && p != NULL; i++) {
		p = reg(p, end, names[i]);
		p = expect(p, end, i + 1 == n ? '}' : ',');
	}
	return (p);
}

/* Two outputs in one register leave the product undefined. */
static bool
distinct(char (*names)[OPERAND_SIZE], unsigned n)
{
	unsigned i, j;

	/* Time: O(n^2) for the few accumulators.  Space: O(1). */
	for (i = 0; i < n; i++)
		for (j = i + 1; j < n; j++)
			if (!strcmp(names[i], names[j]))
				return (false);
	return (true);
}

static const char *
immediate(const char *p, const char *end, unsigned *value)
{
	if (p == NULL)
		return (NULL);
	p = blank(p, end);
	if (p == end || !isdigit((unsigned char)*p) ||
	    (p + 1 < end && isalnum((unsigned char)p[1])))
		return (NULL);
	*value = (unsigned)(*p - '0');
	return (p + 1);
}

static const char *
selector(const char *p, const char *end, unsigned *byte, unsigned *thread)
{
	p = immediate(expect(p, end, '{'), end, byte);
	p = immediate(expect(p, end, ','), end, thread);
	return (expect(p, end, '}'));
}

/* Consume one dot-separated qualifier when it is next. */
static bool
qualifier(const char **p, const char *end, const char *name)
{
	size_t n = strlen(name);

	if ((size_t)(end - *p) <= n || memcmp(*p, name, n) ||
	    ((*p)[n] != '.' && !isspace((unsigned char)(*p)[n])))
		return (false);
	*p += n + ((*p)[n] == '.');
	return (true);
}

static bool
element(const char **p, const char *end, enum element *e)
{
	unsigned i;

	for (i = 0; i < ELEMENTS; i++)
		if (qualifier(p, end, formats[i].name)) {
			*e = i;
			return (true);
		}
	return (false);
}

static bool
f8f6f4(enum element e)
{
	return (e >= E4M3 && e <= E2M1);
}

/* PTX ISA Table 45: the scale vectors and scale types of each kind. */
static bool
kind_scales(enum kind kind, unsigned vec, enum element scale)
{
	switch (kind) {
	case MXF8F6F4:
		return (vec == 1 && scale == UE8M0);
	case MXF4:
		return (vec == 2 && scale == UE8M0);
	case MXF4NVF4:
		return ((vec == 2 && scale == UE8M0) ||
		    (vec == 4 && (scale == UE8M0 || scale == UE4M3)));
	default:
		return (false);
	}
}

/* PTX ISA Table 46: a byte-id is a multiple of the vector size. */
static bool
valid_scales(const struct mma *m, unsigned vec)
{
	return (kind_scales(m->kind, vec, m->scale) &&
	    m->byte_a % vec == 0 && m->byte_a < QUAD &&
	    m->byte_b % vec == 0 && m->byte_b < QUAD &&
	    m->thread_a < 2 && m->thread_b < QUAD);
}

static bool
shape(const char **p, const char *end, struct mma *m)
{
	static const char *const shapes[] = { "m16n8k4", "m16n8k8", "m16n8k16",
	    "m16n8k32", "m16n8k64" };
	static const unsigned k_of[] = { 4, 8, 16, 32, 64 };
	unsigned i;

	m->k = 0;
	for (i = 0; i < sizeof(shapes) / sizeof(shapes[0]) && m->k == 0; i++)
		if (qualifier(p, end, shapes[i]))
			m->k = k_of[i];
	return (m->k != 0 && qualifier(p, end, "row") && qualifier(p, end, "col"));
}

/* The optional .kind, .block_scale and .scale_vec qualifiers. */
static bool
kind(const char **p, const char *end, struct mma *m, unsigned *vec,
    bool *scaled)
{
	static const char *const kinds[] = { [F8F6F4] = "kind::f8f6f4",
	    [MXF8F6F4] = "kind::mxf8f6f4", [MXF4] = "kind::mxf4",
	    [MXF4NVF4] = "kind::mxf4nvf4" };
	static const char *const vectors[] = { [1] = "scale_vec::1X",
	    [2] = "scale_vec::2X", [4] = "scale_vec::4X" };
	unsigned i;

	m->kind = PLAIN;
	for (i = F8F6F4; i <= MXF4NVF4; i++)
		if (qualifier(p, end, kinds[i]))
			m->kind = i;
	*scaled = qualifier(p, end, "block_scale");
	/* mxf4 defaults to 2X and mxf8f6f4 to 1X; mxf4nvf4 names its own. */
	*vec = m->kind == MXF4 ? 2 : m->kind == MXF4NVF4 ? 0 : 1;
	for (i = 1; *scaled && i < sizeof(vectors) / sizeof(vectors[0]); i++)
		if (vectors[i] != NULL && qualifier(p, end, vectors[i]))
			*vec = i;
	return (*vec != 0 && *scaled == (m->kind >= MXF8F6F4));
}

/* Parse the opcode after "mma.sync.aligned.". */
static bool
opcode(const char **p, const char *end, struct mma *m, unsigned *vec,
    bool *scaled)
{
	if (!shape(p, end, m) || !kind(p, end, m, vec, scaled))
		return (false);
	if (!qualifier(p, end, "f32") || !element(p, end, &m->a) ||
	    !element(p, end, &m->b) || !qualifier(p, end, "f32"))
		return (false);
	if (*scaled && !element(p, end, &m->scale))
		return (false);
	return (*p < end && isspace((unsigned char)**p));
}

static bool
fp8(enum element e)
{
	return (e == E4M3 || e == E5M2);
}

/* The container of a form without .kind: BF16, TF32 or FP8, or 0. */
static unsigned
plain_container(const struct mma *m)
{
	if (m->a == BF16 && m->b == BF16 && (m->k == 8 || m->k == 16))
		return (HALF_BITS);
	if (m->a == TF32 && m->b == TF32 && (m->k == 4 || m->k == 8))
		return (WORD_BITS);
	return (m->k == 32 && fp8(m->a) && fp8(m->b) ? BYTE_BITS : 0);
}

/* The element container in bits of a form this file takes, or 0. */
static unsigned
container(const struct mma *m)
{
	switch (m->kind) {
	case PLAIN:
		return (plain_container(m));
	case F8F6F4:
	case MXF8F6F4:
		return (m->k == 32 && f8f6f4(m->a) && f8f6f4(m->b) ? BYTE_BITS : 0);
	default:
		return (m->k == 64 && m->a == E2M1 && m->b == E2M1 ?
		    BYTE_BITS / 2 : 0);
	}
}

/* Shapes, element types and kinds of the PTX ISA mma syntax this file takes. */
static bool
form(struct mma *m)
{
	m->container = container(m);
	if (m->container == 0)
		return (false);
	/* A quad holds a column of B: k / 4 elements in each lane. */
	m->per = WORD_BITS / m->container;
	m->b_regs = m->k / QUAD / m->per;
	m->a_regs = 2 * m->b_regs;
	return (true);
}

/* Emit the binary32 bits of the element at bit shift of src into %__cn_v. */
static void
decode(FILE *out, enum element type, const char *src, unsigned shift)
{
	const struct small_float *f = &formats[type];
	unsigned magnitude, width;

	if (type == BF16) {
		if (shift == 0)
			fprintf(out, "shl.b32 %%__cn_v,%s,%u;", src, BF16_SHIFT);
		else
			fprintf(out, "and.b32 %%__cn_v,%s,0x%x;", src, 0xffff0000u);
		return;
	}
	if (type == TF32) {
		fprintf(out, "and.b32 %%__cn_v,%s,0x%x;", src, TF32_MASK);
		return;
	}
	if (type == UE8M0) {
		/* 2^(code - 127); code 0 is the binary32 subnormal 2^-127
		 * and code 255 is NaN. */
		fprintf(out, "shr.u32 %%__cn_c,%s,%u;and.b32 %%__cn_c,%%__cn_c,%u;"
		    "shl.b32 %%__cn_v,%%__cn_c,%u;"
		    "sub.u32 %%__cn_t,%%__cn_c,1;shr.s32 %%__cn_t,%%__cn_t,%u;"
		    "and.b32 %%__cn_t,%%__cn_t,0x%x;or.b32 %%__cn_v,%%__cn_v,%%__cn_t;"
		    "sub.u32 %%__cn_t,%u,%%__cn_c;shr.s32 %%__cn_t,%%__cn_t,%u;"
		    "and.b32 %%__cn_t,%%__cn_t,0x%x;or.b32 %%__cn_v,%%__cn_v,%%__cn_t;",
		    src, shift, UINT8_MAX, SINGLE_FRACTION, WORD_BITS - 1,
		    SINGLE_QUIET, UE8M0_NAN - 1, WORD_BITS - 1, SINGLE_QUIET);
		return;
	}
	magnitude = f->exponent + f->mantissa;
	width = magnitude + f->sign;
	/* significand = mantissa | (exponent != 0) << M, exponent = max(e, 1),
	 * value = significand * 2^(exponent - bias - M), exact in binary32. */
	fprintf(out, "shr.u32 %%__cn_c,%s,%u;and.b32 %%__cn_c,%%__cn_c,%u;"
	    "and.b32 %%__cn_m,%%__cn_c,%u;"
	    "shr.u32 %%__cn_e,%%__cn_c,%u;and.b32 %%__cn_e,%%__cn_e,%u;"
	    "sub.u32 %%__cn_t,0,%%__cn_e;shr.u32 %%__cn_t,%%__cn_t,%u;"
	    "shl.b32 %%__cn_v,%%__cn_t,%u;or.b32 %%__cn_m,%%__cn_m,%%__cn_v;"
	    "xor.b32 %%__cn_t,%%__cn_t,1;add.u32 %%__cn_e,%%__cn_e,%%__cn_t;"
	    "add.u32 %%__cn_e,%%__cn_e,%u;shl.b32 %%__cn_e,%%__cn_e,%u;"
	    "cvt.rn.f32.u32 %%__cn_f,%%__cn_m;mov.b32 %%__cn_g,%%__cn_e;"
	    "mul.rn.f32 %%__cn_f,%%__cn_f,%%__cn_g;mov.b32 %%__cn_v,%%__cn_f;",
	    src, shift, (1U << width) - 1, (1U << f->mantissa) - 1,
	    f->mantissa, (1U << f->exponent) - 1, WORD_BITS - 1, f->mantissa,
	    SINGLE_BIAS - f->bias - f->mantissa, SINGLE_FRACTION);
	if (f->sign)
		fprintf(out, "shr.u32 %%__cn_t,%%__cn_c,%u;shl.b32 %%__cn_t,%%__cn_t,%u;"
		    "or.b32 %%__cn_v,%%__cn_v,%%__cn_t;", magnitude, WORD_BITS - 1);
	if (f->special) {
		/* Infinity or NaN: the all-ones binary32 exponent, the
		 * mantissa on top and the sign kept; select by mask. */
		fprintf(out, "and.b32 %%__cn_m,%%__cn_c,%u;sub.u32 %%__cn_t,%%__cn_m,%u;"
		    "shr.s32 %%__cn_t,%%__cn_t,%u;"
		    "and.b32 %%__cn_m,%%__cn_c,%u;shl.b32 %%__cn_m,%%__cn_m,%u;"
		    "or.b32 %%__cn_m,%%__cn_m,0x%x;and.b32 %%__cn_e,%%__cn_v,0x%x;"
		    "or.b32 %%__cn_m,%%__cn_m,%%__cn_e;"
		    "xor.b32 %%__cn_v,%%__cn_v,%%__cn_m;and.b32 %%__cn_v,%%__cn_v,%%__cn_t;"
		    "xor.b32 %%__cn_v,%%__cn_v,%%__cn_m;",
		    (1U << magnitude) - 1, f->special, WORD_BITS - 1,
		    (1U << f->mantissa) - 1, SINGLE_FRACTION - f->mantissa,
		    SINGLE_INFINITY, 1U << (WORD_BITS - 1));
	}
}

/* Decode element e of src into the binary32 register dst, scaled when
 * scale is set. */
static void
load(FILE *out, const struct mma *m, enum element type, const char *src,
    unsigned e, const char *dst, const char *scale)
{
	unsigned shift = e * m->container;

	if (type == E2M1 && m->container == BYTE_BITS)
		shift += E2M1_BYTE_PADDING;
	decode(out, type, src, shift);
	fprintf(out, "mov.b32 %s,%%__cn_v;", dst);
	if (scale != NULL)
		fprintf(out, "mul.rn.f32 %s,%s,%s;", dst, dst, scale);
}

/* Decode scale byte of %__cn_w into the binary32 register dst. */
static void
scale(FILE *out, const struct mma *m, unsigned byte, const char *dst)
{
	decode(out, m->scale, "%__cn_w", byte * BYTE_BITS);
	fprintf(out, "mov.b32 %s,%%__cn_v;", dst);
}

/* Scale factors of this lane: rows groupID and groupID + 8, columns
 * 2 * threadID_in_group and the next (PTX ISA 9.7.16.3). */
static void
gather_scales(FILE *out, const struct mma *m)
{
	static const unsigned row_thread[2] = { SCALE_A_FIRST_ROWS_THREAD,
	    SCALE_A_LAST_ROWS_THREAD };
	char dst[OPERAND_SIZE];
	unsigned h, j;

	for (h = 0; h < 2; h++) {
		fprintf(out, "and.b32 %%__cn_i,%%__cn_l,%u;or.b32 %%__cn_i,%%__cn_i,%u;"
		    "shfl.sync.idx.b32 %%__cn_w,%s,%%__cn_i,%u,0x%x;",
		    ~(unsigned)(QUAD - 1), 2 * m->thread_a + row_thread[h], m->sa,
		    PTX_WARP_SIZE - 1, UINT32_MAX);
		for (j = 0; j < m->chunks; j++) {
			snprintf(dst, sizeof(dst), "%%__cn_sa%u", h * MAX_CHUNKS + j);
			scale(out, m, m->byte_a + j, dst);
		}
	}
	for (h = 0; h < 2; h++) {
		fprintf(out, "and.b32 %%__cn_i,%%__cn_l,%u;shl.b32 %%__cn_i,%%__cn_i,%u;"
		    "add.u32 %%__cn_i,%%__cn_i,%u;"
		    "shfl.sync.idx.b32 %%__cn_w,%s,%%__cn_i,%u,0x%x;",
		    QUAD - 1, QUAD_PAIR_SHIFT, h * QUAD + m->thread_b, m->sb,
		    PTX_WARP_SIZE - 1, UINT32_MAX);
		for (j = 0; j < m->chunks; j++) {
			snprintf(dst, sizeof(dst), "%%__cn_sb%u", h * MAX_CHUNKS + j);
			scale(out, m, m->byte_b + j, dst);
		}
	}
}

/* The k slots lane s of each quad holds, for one quad thread. */
static void
products(FILE *out, const struct mma *m, unsigned s)
{
	unsigned slots = m->b_regs * m->per, slot, j, e, h, chunk, k;
	char a_scale[OPERAND_SIZE], b_scale[2][OPERAND_SIZE];
	char ra[OPERAND_SIZE], rb[2][OPERAND_SIZE];

	fprintf(out, "and.b32 %%__cn_i,%%__cn_l,%u;or.b32 %%__cn_i,%%__cn_i,%u;",
	    ~(unsigned)(QUAD - 1), s);
	for (j = 0; j < m->a_regs; j++)
		fprintf(out, "shfl.sync.idx.b32 %%__cn_a%u,%s,%%__cn_i,%u,0x%x;",
		    j, m->ra[j], PTX_WARP_SIZE - 1, UINT32_MAX);
	/* Columns 2 * threadID_in_group and the next live in quads 2t and 2t + 1. */
	fprintf(out, "and.b32 %%__cn_i,%%__cn_l,%u;shl.b32 %%__cn_i,%%__cn_i,%u;"
	    "add.u32 %%__cn_i,%%__cn_i,%u;", QUAD - 1, QUAD_PAIR_SHIFT, s);
	for (h = 0; h < 2; h++) {
		if (h)
			fprintf(out, "add.u32 %%__cn_i,%%__cn_i,%u;", QUAD);
		for (j = 0; j < m->b_regs; j++)
			fprintf(out, "shfl.sync.idx.b32 %%__cn_b%u,%s,%%__cn_i,%u,0x%x;",
			    h * MAX_B_REGS + j, m->rb[j], PTX_WARP_SIZE - 1, UINT32_MAX);
	}
	for (slot = 0; slot < slots; slot++) {
		j = slot / m->per;
		e = slot % m->per;
		k = j * (m->k / 2) + s * m->per + e;
		chunk = k * m->chunks / m->k;
		for (h = 0; h < 2; h++) {
			snprintf(rb[h], sizeof(rb[h]), "%%__cn_b%u", h * MAX_B_REGS + j);
			snprintf(b_scale[h], sizeof(b_scale[h]), "%%__cn_sb%u",
			    h * MAX_CHUNKS + chunk);
			load(out, m, m->b, rb[h], e, h ? "%__cn_y" : "%__cn_x",
			    m->chunks ? b_scale[h] : NULL);
		}
		for (h = 0; h < 2; h++) {
			snprintf(ra, sizeof(ra), "%%__cn_a%u", 2 * j + h);
			snprintf(a_scale, sizeof(a_scale), "%%__cn_sa%u",
			    h * MAX_CHUNKS + chunk);
			load(out, m, m->a, ra, e, "%__cn_z", m->chunks ? a_scale : NULL);
			fprintf(out, "fma.rn.f32 %%__cn_d%u,%%__cn_z,%%__cn_x,%%__cn_d%u;"
			    "fma.rn.f32 %%__cn_d%u,%%__cn_z,%%__cn_y,%%__cn_d%u;",
			    2 * h, 2 * h, 2 * h + 1, 2 * h + 1);
		}
	}
}

static void
emit(FILE *out, const struct mma *m)
{
	unsigned i, s;

	fprintf(out, "{ .reg .b32 %%__cn_l; .reg .b32 %%__cn_i; .reg .b32 %%__cn_w;"
	    ".reg .b32 %%__cn_c; .reg .b32 %%__cn_m; .reg .b32 %%__cn_e;"
	    ".reg .b32 %%__cn_t; .reg .b32 %%__cn_v; .reg .f32 %%__cn_f;"
	    ".reg .f32 %%__cn_g; .reg .f32 %%__cn_x; .reg .f32 %%__cn_y;"
	    ".reg .f32 %%__cn_z; .reg .f32 %%__cn_d<%u>; .reg .b32 %%__cn_a<%u>;"
	    ".reg .b32 %%__cn_b<%u>;", ACCUMULATORS, MAX_A_REGS, 2 * MAX_B_REGS);
	if (m->chunks)
		fprintf(out, ".reg .f32 %%__cn_sa<%u>; .reg .f32 %%__cn_sb<%u>;",
		    2 * MAX_CHUNKS, 2 * MAX_CHUNKS);
	(void)ptx_lane(out, "%__cn_l", "%laneid");
	for (i = 0; i < ACCUMULATORS; i++)
		fprintf(out, "mov.b32 %%__cn_d%u,%s;", i, m->c[i]);
	if (m->chunks)
		gather_scales(out, m);
	for (s = 0; s < QUAD; s++)
		products(out, m, s);
	for (i = 0; i < ACCUMULATORS; i++)
		fprintf(out, "mov.b32 %s,%%__cn_d%u;", m->d[i], i);
	fputs("}", out);
}

const char *
ptx_mma(FILE *out, const char *p, const char *end)
{
	static const char prefix[] = "mma.sync.aligned.";
	struct mma m;
	unsigned vec;
	bool scaled;

	memset(&m, 0, sizeof(m));
	if ((size_t)(end - p) <= sizeof(prefix) - 1 ||
	    memcmp(p, prefix, sizeof(prefix) - 1))
		return (NULL);
	p += sizeof(prefix) - 1;
	if (!opcode(&p, end, &m, &vec, &scaled) || !form(&m))
		return (NULL);
	p = vector(p, end, m.d, ACCUMULATORS);
	if (p == NULL || !distinct(m.d, ACCUMULATORS))
		return (NULL);
	p = vector(expect(p, end, ','), end, m.ra, m.a_regs);
	p = vector(expect(p, end, ','), end, m.rb, m.b_regs);
	p = vector(expect(p, end, ','), end, m.c, ACCUMULATORS);
	if (scaled) {
		p = reg(expect(p, end, ','), end, m.sa);
		p = selector(expect(p, end, ','), end, &m.byte_a, &m.thread_a);
		p = reg(expect(p, end, ','), end, m.sb);
		p = selector(expect(p, end, ','), end, &m.byte_b, &m.thread_b);
		if (p == NULL || !valid_scales(&m, vec))
			return (NULL);
		m.chunks = vec;
	}
	p = expect(p, end, ';');
	if (p == NULL)
		return (NULL);
	emit(out, &m);
	return (p);
}
