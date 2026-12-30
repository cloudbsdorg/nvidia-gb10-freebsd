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
#include "ptx_lower_mma.h"

/* Emit the binary32 bits of the element at bit shift of src into %__cn_v. */
static void
decode(FILE *out, enum element type, const char *src, unsigned shift)
{
	const struct small_float *f = &mma_formats[type];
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
	if (!mma_opcode(&p, end, &m, &vec, &scaled) || !mma_form(&m))
		return (NULL);
	p = mma_vector(p, end, m.d, ACCUMULATORS);
	if (p == NULL || !mma_distinct(m.d, ACCUMULATORS))
		return (NULL);
	p = mma_vector(mma_expect(p, end, ','), end, m.ra, m.a_regs);
	p = mma_vector(mma_expect(p, end, ','), end, m.rb, m.b_regs);
	p = mma_vector(mma_expect(p, end, ','), end, m.c, ACCUMULATORS);
	if (scaled) {
		p = mma_reg(mma_expect(p, end, ','), end, m.sa);
		p = mma_selector(mma_expect(p, end, ','), end, &m.byte_a, &m.thread_a);
		p = mma_reg(mma_expect(p, end, ','), end, m.sb);
		p = mma_selector(mma_expect(p, end, ','), end, &m.byte_b, &m.thread_b);
		if (p == NULL || !mma_valid_scales(&m, vec))
			return (NULL);
		m.chunks = vec;
	}
	p = mma_expect(p, end, ';');
	if (p == NULL)
		return (NULL);
	emit(out, &m);
	return (p);
}
