/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <ctype.h>
#include <stdint.h>
#include <string.h>

#include "ptx_lower.h"

/* PTX ISA, special registers. Threads in a CTA are grouped into
 * warps in x-major linear order, including the final partial warp. */
#define PTX_WARP_SIZE 32
enum lane_register {
	LANE_ID, LANE_EQ, LANE_LT, LANE_LE, LANE_GE, LANE_GT, LANE_UNKNOWN
};

static enum lane_register
lane_register_name(const char *src)
{
	static const char *const names[] = {
		[LANE_ID] = "%laneid", [LANE_EQ] = "%lanemask_eq",
		[LANE_LT] = "%lanemask_lt", [LANE_LE] = "%lanemask_le",
		[LANE_GE] = "%lanemask_ge", [LANE_GT] = "%lanemask_gt"
	};

	for (enum lane_register reg = LANE_ID; reg < LANE_UNKNOWN; reg++)
		if (strcmp(src, names[reg]) == 0)
			return (reg);
	return (LANE_UNKNOWN);
}

bool
ptx_lane(FILE *out, const char *dst, const char *src)
{
	enum lane_register reg = lane_register_name(src);

	if (reg == LANE_UNKNOWN)
		return (false);
	fprintf(out, "{ .reg .b32 %%__cn_x; .reg .b32 %%__cn_y;"
	    "mov.u32 %%__cn_x,%%tid.z; mov.u32 %%__cn_y,%%ntid.y;"
	    "mul.lo.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "mov.u32 %%__cn_y,%%tid.y; add.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "mov.u32 %%__cn_y,%%ntid.x; mul.lo.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "mov.u32 %%__cn_y,%%tid.x; add.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
	    "and.b32 %%__cn_x,%%__cn_x,%u;", PTX_WARP_SIZE - 1);
	if (reg != LANE_ID)
		fputs("shl.b32 %__cn_x,1,%__cn_x;", out);
	/* Double the one-hot bit modulo 2^32 before subtracting one
	 * for the inclusive mask. Lane 31 then yields all ones. */
	if (reg == LANE_LE || reg == LANE_GT)
		fputs("add.u32 %__cn_x,%__cn_x,%__cn_x;", out);
	if (reg != LANE_ID && reg != LANE_EQ)
		fputs("sub.u32 %__cn_x,%__cn_x,1;", out);
	if (reg == LANE_GE || reg == LANE_GT)
		fputs("not.b32 %__cn_x,%__cn_x;", out);
	fprintf(out, "mov.b32 %s,%%__cn_x; }", dst);
	return (true);
}

/* PTX movmatrix m8n8, figures 112 and 113. Four lanes hold one row.
 * Lane i needs column i/4 from rows 2*(i%4) and 2*(i%4)+1. Both
 * shuffles read the original register before an in-place write. */
void
ptx_transpose(FILE *out, const char *dst, const char *src)
{
	enum { HALF = 16, ROW_LANES = 4, ROW_SHIFT = 2, PAIR_SHIFT = ROW_SHIFT + 1 };

	fputs("{ .reg .b32 %__cn_n; .reg .b32 %__cn_t; .reg .b32 %__cn_s;"
	    ".reg .b32 %__cn_m; .reg .b32 %__cn_r;", out);
	(void)ptx_lane(out, "%__cn_n", "%laneid");
	fprintf(out, "and.b32 %%__cn_t,%%__cn_n,%u;"
	    "shl.b32 %%__cn_t,%%__cn_t,%u;"
	    "shr.u32 %%__cn_s,%%__cn_n,%u;"
	    "or.b32 %%__cn_t,%%__cn_t,%%__cn_s;",
	    ROW_LANES - 1, PAIR_SHIFT, PAIR_SHIFT);
	fprintf(out, "shfl.sync.idx.b32 %%__cn_m,%s,%%__cn_t,%u,0x%x;"
	    "add.u32 %%__cn_t,%%__cn_t,%u;"
	    "shfl.sync.idx.b32 %%__cn_r,%s,%%__cn_t,%u,0x%x;",
	    src, PTX_WARP_SIZE - 1, UINT32_MAX, ROW_LANES,
	    src, PTX_WARP_SIZE - 1, UINT32_MAX);
	fprintf(out, "and.b32 %%__cn_n,%%__cn_n,%u;"
	    "mul.lo.u32 %%__cn_n,%%__cn_n,%u;"
	    "shr.u32 %%__cn_m,%%__cn_m,%%__cn_n;"
	    "and.b32 %%__cn_m,%%__cn_m,%u;"
	    "shr.u32 %%__cn_r,%%__cn_r,%%__cn_n;"
	    "shl.b32 %%__cn_r,%%__cn_r,%u;"
	    "or.b32 %s,%%__cn_m,%%__cn_r; }",
	    ROW_LANES, HALF / ROW_LANES, UINT16_MAX, HALF, dst);
}

/* PTX ISA, stmatrix m8n8. Lanes 8*k through 8*k+7 supply the
 * independent shared row addresses for matrix k. Four lanes write
 * consecutive words of each row after a full-warp rendezvous. */
void
ptx_store_fragment(FILE *out, unsigned matrix, bool transposed,
    const char *address, const char *src)
{
	enum { ROWS = 8, ROW_LANES = 4, ROW_SHIFT = 2 };

	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y;"
	    ".reg .b32 %__cn_v; .reg .b32 %__cn_vaddr; .reg .b64 %__cn_ptr;", out);
	if (transposed) {
		ptx_transpose(out, "%__cn_v", src);
		src = "%__cn_v";
	}
	(void)ptx_lane(out, "%__cn_vaddr", "%laneid");
	fprintf(out, "shr.u32 %%__cn_x,%%__cn_vaddr,%u;"
	    "add.u32 %%__cn_x,%%__cn_x,%u;"
	    "shfl.sync.idx.b32 %%__cn_y,%s,%%__cn_x,%u,0x%x;"
	    "and.b32 %%__cn_x,%%__cn_vaddr,%u;"
	    "mul.lo.u32 %%__cn_x,%%__cn_x,%zu;"
	    "add.u32 %%__cn_y,%%__cn_y,%%__cn_x;"
	    "cvt.u64.u32 %%__cn_ptr,%%__cn_y;"
	    "st.shared.b32 [%%__cn_ptr],%s; }",
	    ROW_SHIFT, matrix * ROWS, address, PTX_WARP_SIZE - 1,
	    UINT32_MAX, ROW_LANES - 1, sizeof(uint32_t), src);
}

/* PTX ISA 9.7.16.5.3 and 9.7.16.5.9. Each group supplies one row
 * of A and one column of B in four consecutive packed words. */
enum {
	GROUP_LANES = 4, COLUMNS_PER_LANE = 2,
	WORD_BITS = 32, ELEMENT_BITS = 8, SIGN_SHIFT = WORD_BITS - ELEMENT_BITS
};

const struct mma_form *
ptx_mma_form(const char *p, const char *end)
{
	static const struct mma_form forms[] = {
		{ .op = "mma.sync.aligned.m8n8k16.row.col.s32.s8.s8.s32",
		  .input = MMA_S8, .outputs = PAIR, .blocks = 1 },
		{ .op = "mma.sync.aligned.m16n8k16.row.col.s32.s8.s8.s32",
		  .input = MMA_S8, .outputs = QUAD, .blocks = 1 },
		{ .op = "mma.sync.aligned.m16n8k4.row.col.f32.tf32.tf32.f32",
		  .input = MMA_TF32, .outputs = QUAD, .blocks = 1 },
		{ .op = "mma.sync.aligned.m16n8k8.row.col.f32.tf32.tf32.f32",
		  .input = MMA_TF32, .outputs = QUAD, .blocks = PAIR },
		{ .op = "mma.sync.aligned.m16n8k8.row.col.f32.f16.f16.f32",
		  .input = MMA_F16, .outputs = QUAD, .blocks = 1 },
		{ .op = "mma.sync.aligned.m16n8k8.row.col.f16.f16.f16.f16",
		  .input = MMA_F16, .outputs = PAIR, .blocks = 1 },
		{ .op = "mma.sync.aligned.m16n8k16.row.col.f32.bf16.bf16.f32",
		  .input = MMA_BF16, .outputs = QUAD, .blocks = PAIR },
#define FP8_FORM(kind, a, b) \
		{ .op = "mma.sync.aligned.m16n8k32.row.col.f32." a "." b ".f32", \
		  .input = kind, .outputs = QUAD, .blocks = PAIR }, \
		{ .op = "mma.sync.aligned.kind::f8f6f4.m16n8k32.row.col.f32." \
		  a "." b ".f32", .input = kind, .outputs = QUAD, .blocks = PAIR }
		FP8_FORM(MMA_E4M3_E4M3, "e4m3", "e4m3"),
		FP8_FORM(MMA_E4M3_E5M2, "e4m3", "e5m2"),
		FP8_FORM(MMA_E5M2_E4M3, "e5m2", "e4m3"),
		FP8_FORM(MMA_E5M2_E5M2, "e5m2", "e5m2")
#undef FP8_FORM
	};

	for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
		size_t n = strlen(forms[i].op);

		if ((size_t)(end - p) > n && isspace((unsigned char)p[n]) &&
		    !memcmp(p, forms[i].op, n))
			return (&forms[i]);
	}
	return (NULL);
}

static bool
reserved(const struct vector_access *v)
{
	static const char prefix[] = "%__cn_";

	for (unsigned i = 0; i < v->count; i++)
		if (!strncmp(v->reg[i], prefix, sizeof(prefix) - 1))
			return (true);
	return (false);
}

static void
dot_word(FILE *out, unsigned acc)
{
	for (unsigned shift = 0; shift < WORD_BITS; shift += ELEMENT_BITS)
		fprintf(out, "shl.b32 %%__cn_x,%%__cn_a,%u;"
		    "shl.b32 %%__cn_y,%%__cn_b,%u;"
		    "shr.s32 %%__cn_x,%%__cn_x,%u;"
		    "shr.s32 %%__cn_y,%%__cn_y,%u;"
		    "mul.lo.u32 %%__cn_x,%%__cn_x,%%__cn_y;"
		    "add.u32 %%__cn_c%u,%%__cn_c%u,%%__cn_x;",
		    shift, shift, SIGN_SHIFT, SIGN_SHIFT, acc, acc);
}

static void
gather_word(FILE *out, const char *src, const char *base, unsigned offset,
    const char *dst)
{
	fprintf(out, "add.u32 %%__cn_i,%s,%u;"
	    "shfl.sync.idx.b32 %s,%s,%%__cn_i,%u,0x%x;",
	    base, offset, dst, src, PTX_WARP_SIZE - 1, UINT32_MAX);
}

/* PTX ISA 9.7.16.5.8. A packed BF16 register supplies consecutive
 * terms, low half first. Each widens to the high half of binary32. */
static void
dot_bfloat_pair(FILE *out, unsigned acc)
{
	enum { BFLOAT_BITS = WORD_BITS / PAIR };
	const uint32_t high = UINT32_MAX << BFLOAT_BITS;

	fprintf(out, "shl.b32 %%__cn_x,%%__cn_a,%u;"
	    "shl.b32 %%__cn_y,%%__cn_b,%u;"
	    "fma.rn.f32 %%__cn_c%u,%%__cn_x,%%__cn_y,%%__cn_c%u;"
	    "and.b32 %%__cn_x,%%__cn_a,%u;"
	    "and.b32 %%__cn_y,%%__cn_b,%u;"
	    "fma.rn.f32 %%__cn_c%u,%%__cn_x,%%__cn_y,%%__cn_c%u;",
	    BFLOAT_BITS, BFLOAT_BITS, acc, acc, high, high, acc, acc);
}

/* PTX ISA 9.7.16.5.6. The low and high elements contribute
 * successive products. Accumulate in binary32 for either C type. */
static void
dot_half_pair(FILE *out, unsigned acc)
{
	for (unsigned lane = 0; lane < PAIR; lane++) {
		ptx_unpack_half(out, "%__cn_left", "%__cn_a", lane);
		ptx_unpack_half(out, "%__cn_right", "%__cn_b", lane);
		fprintf(out, "fma.rn.f32 %%__cn_c%u,%%__cn_left,"
		    "%%__cn_right,%%__cn_c%u;", acc, acc);
	}
}

static bool
fp8_input(enum mma_input input)
{
	return (input >= MMA_E4M3_E4M3);
}

/* Operand formats of a mixed-format FP8 product. */
static bool
fp8_e4m3(enum mma_input input, bool left)
{
	if (left)
		return (input == MMA_E4M3_E4M3 || input == MMA_E4M3_E5M2);
	return (input == MMA_E4M3_E4M3 || input == MMA_E5M2_E4M3);
}

/* PTX ISA 9.7.16.5.9. A packed word holds four consecutive terms, the
 * lowest byte first. Widen each exactly to binary32 in prefix0..prefix3
 * by way of the binary16 pair conversion for each 16-bit half. */
static void
decode_fp8_word(FILE *out, const char *src, const char *prefix, bool e4m3)
{
	enum { HALF_BITS = WORD_BITS / PAIR };

	for (unsigned half = 0; half < PAIR; half++) {
		fprintf(out, "shr.u32 %%__cn_x,%s,%u;"
		    "cvt.u16.u32 %%__cn_h,%%__cn_x;", src, half * HALF_BITS);
		ptx_fp8(out, e4m3, false, "%__cn_f", "%__cn_h", "%__cn_h");
		for (unsigned lane = 0; lane < PAIR; lane++) {
			char dst[REGISTER_SIZE];

			(void)snprintf(dst, sizeof(dst), "%s%u", prefix,
			    half * PAIR + lane);
			ptx_unpack_half(out, dst, "%__cn_f", lane);
		}
	}
}

static void
dot_fp8_word(FILE *out, unsigned acc)
{
	for (unsigned i = 0; i < GROUP_LANES; i++)
		fprintf(out, "fma.rn.f32 %%__cn_c%u,%%__cn_p%u,%%__cn_q%u,"
		    "%%__cn_c%u;", acc, i, i, acc);
}

/* PTX ISA 9.7.16.5.6-7. Each additional k4 block contributes
 * two A registers (rows 0-7 and 8-15) and one B register per lane.
 * Native cvt.rna.tf32.f32 stores TF32 in a binary32 word. */
static void
multiply_block(FILE *out, enum mma_input input, unsigned block,
    const struct vector_access *a, const struct vector_access *b)
{
	unsigned rows = a->count / b->count;

	for (unsigned k = 0; k < GROUP_LANES; k++) {
		for (unsigned col = 0; col < COLUMNS_PER_LANE; col++) {
			gather_word(out, b->reg[block], "%__cn_col",
			    col * GROUP_LANES + k, "%__cn_b");
			if (fp8_input(input))
				decode_fp8_word(out, "%__cn_b", "%__cn_q",
				    fp8_e4m3(input, false));
			for (unsigned row = 0; row < rows; row++) {
				unsigned acc = row * COLUMNS_PER_LANE + col;

				gather_word(out, a->reg[block * rows + row],
				    "%__cn_row", k, "%__cn_a");
				if (fp8_input(input)) {
					decode_fp8_word(out, "%__cn_a", "%__cn_p",
					    fp8_e4m3(input, true));
					dot_fp8_word(out, acc);
				} else if (input == MMA_S8)
					dot_word(out, acc);
				else if (input == MMA_F16)
					dot_half_pair(out, acc);
				else if (input == MMA_BF16)
					dot_bfloat_pair(out, acc);
				else
					fprintf(out, "fma.rn.f32 %%__cn_c%u,"
					    "%%__cn_a,%%__cn_b,%%__cn_c%u;", acc, acc);
			}
		}
	}
}

bool
ptx_mma(FILE *out, enum mma_input input, const struct vector_access *d,
    const struct vector_access *a, const struct vector_access *b,
    const struct vector_access *c)
{
	static const char *const acc[QUAD] = {
		"%__cn_c0", "%__cn_c1", "%__cn_c2", "%__cn_c3"
	};
	bool packed = input == MMA_F16 && d->count == PAIR;
	unsigned i, count = packed ? QUAD : d->count;

	if (reserved(d) || reserved(a) || reserved(b) || reserved(c))
		return (false);
	fputs("{ .reg .b32 %__cn_x; .reg .b32 %__cn_y; .reg .b32 %__cn_a;"
	    ".reg .b32 %__cn_b; .reg .b32 %__cn_i; .reg .b32 %__cn_row;"
	    ".reg .b32 %__cn_col;", out);
	if (input == MMA_F16)
		fputs(".reg .b32 %__cn_left; .reg .b32 %__cn_right;", out);
	if (fp8_input(input)) {
		fputs(".reg .b16 %__cn_h; .reg .b32 %__cn_f;", out);
		for (i = 0; i < GROUP_LANES; i++)
			fprintf(out, ".reg .b32 %%__cn_p%u; .reg .b32 %%__cn_q%u;", i, i);
	}
	for (i = 0; i < count; i++)
		fprintf(out, ".reg .b32 %s;", acc[i]);
	(void)ptx_lane(out, "%__cn_i", "%laneid");
	fprintf(out, "and.b32 %%__cn_row,%%__cn_i,%u;"
	    "and.b32 %%__cn_col,%%__cn_i,%u;"
	    "mul.lo.u32 %%__cn_col,%%__cn_col,%u;",
	    PTX_WARP_SIZE - GROUP_LANES, GROUP_LANES - 1,
	    GROUP_LANES * COLUMNS_PER_LANE);
	for (i = 0; i < count; i++) {
		if (packed)
			ptx_unpack_half(out, acc[i], c->reg[i / PAIR], i % PAIR);
		else
			fprintf(out, "mov.b32 %s,%s;", acc[i], c->reg[i]);
	}
	for (i = 0; i < b->count; i++)
		multiply_block(out, input, i, a, b);
	/* Delay writes until every lane has read all source fragments. */
	for (i = 0; i < d->count; i++) {
		if (packed)
			ptx_pack(out, false, d->reg[i], acc[i * PAIR + 1], acc[i * PAIR]);
		else
			fprintf(out, "mov.b32 %s,%s;", d->reg[i], acc[i]);
	}
	fputs("}", out);
	return (true);
}
