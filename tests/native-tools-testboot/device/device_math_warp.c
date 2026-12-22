/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Warp matrix multiply-accumulate exercises of device_math: one warp runs
 * one mma, and every lane's four results are compared with a host
 * reference.  The fragment layouts, element formats and scale selectors
 * are those of the public PTX ISA, sections 9.7.16.3 and 9.7.16.5.6 to
 * 9.7.16.5.11; inputs are chosen so every sum is exact in binary32.
 */
#include <cuda.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "device_math.h"

#define WARP 32
#define ROWS 16
#define COLS 8
#define MAX_K 64
#define A_WORDS 4
#define B_WORDS 2
#define C_WORDS 4
#define MAX_CHUNKS 4
/* Per lane input: A, B, C, scale A and scale B words. */
#define LANE_WORDS (A_WORDS + B_WORDS + C_WORDS + 2)
#define SCALE_A_WORD (A_WORDS + B_WORDS + C_WORDS)
#define SCALE_B_WORD (SCALE_A_WORD + 1)
#define PTX_BYTES 4096

enum format { BF16, TF32, E4M3, E5M2, E2M1, UE8M0, UE4M3 };

/* exponent bits, mantissa bits, bias, signed */
static const struct { unsigned exponent, mantissa, bias, sign; } small[] = {
	[E4M3] = { 4, 3, 7, 1 }, [E5M2] = { 5, 2, 15, 1 },
	[E2M1] = { 2, 1, 1, 1 }, [UE4M3] = { 4, 3, 7, 0 },
};

struct warp_case {
	const char *name, *opcode;
	unsigned k, container, a_words, b_words;
	enum format a, b, scale;
	unsigned chunks, byte_a, thread_a, byte_b, thread_b;
	/* kind::f8f6f4 bytes keep E2M1 in bits 2 to 5 */
	unsigned padding;
};

#define WCASE(label, op, kk, bits, aw, bw, fa, fb) \
	{ .name = label, .opcode = op, .k = kk, .container = bits, \
	  .a_words = aw, .b_words = bw, .a = fa, .b = fb }

static const struct warp_case cases[] = {
	WCASE("mma_bf16", "mma.sync.aligned.m16n8k16.row.col.f32.bf16.bf16.f32",
	    16, 16, 4, 2, BF16, BF16),
	WCASE("mma_bf16k8", "mma.sync.aligned.m16n8k8.row.col.f32.bf16.bf16.f32",
	    8, 16, 2, 1, BF16, BF16),
	WCASE("mma_tf32", "mma.sync.aligned.m16n8k8.row.col.f32.tf32.tf32.f32",
	    8, 32, 4, 2, TF32, TF32),
	WCASE("mma_fp8", "mma.sync.aligned.m16n8k32.row.col.f32.e4m3.e5m2.f32",
	    32, 8, 4, 2, E4M3, E5M2),
	{ .name = "mma_f8f6f4", .opcode =
	    "mma.sync.aligned.m16n8k32.row.col.kind::f8f6f4.f32.e4m3.e2m1.f32",
	    .k = 32, .container = 8, .a_words = 4, .b_words = 2, .a = E4M3,
	    .b = E2M1, .padding = 2 },
	{ .name = "mma_mxf4", .opcode = "mma.sync.aligned.m16n8k64.row.col."
	    "kind::mxf4.block_scale.scale_vec::2X.f32.e2m1.e2m1.f32.ue8m0",
	    .k = 64, .container = 4, .a_words = 4, .b_words = 2, .a = E2M1,
	    .b = E2M1, .scale = UE8M0, .chunks = 2, .byte_a = 2, .thread_a = 1,
	    .byte_b = 0, .thread_b = 3 },
	{ .name = "mma_nvf4", .opcode = "mma.sync.aligned.m16n8k64.row.col."
	    "kind::mxf4nvf4.block_scale.scale_vec::4X.f32.e2m1.e2m1.f32.ue4m3",
	    .k = 64, .container = 4, .a_words = 4, .b_words = 2, .a = E2M1,
	    .b = E2M1, .scale = UE4M3, .chunks = 4, .thread_a = 0,
	    .thread_b = 1 },
};

static float
bits_float(uint32_t bits)
{
	float f;

	memcpy(&f, &bits, sizeof(f));
	return (f);
}

static float
decode(enum format f, uint32_t code)
{
	unsigned e, m, magnitude;
	float v;

	if (f == BF16)
		return (bits_float(code << 16));
	if (f == TF32)
		return (bits_float(code & 0xffffe000u));
	if (f == UE8M0)
		return (ldexpf(1.0f, (int)code - 127));
	magnitude = small[f].exponent + small[f].mantissa;
	e = (code >> small[f].mantissa) & ((1u << small[f].exponent) - 1);
	m = code & ((1u << small[f].mantissa) - 1);
	v = ldexpf((float)(m + (e ? 1u << small[f].mantissa : 0)),
	    (int)(e ? e : 1) - (int)small[f].bias - (int)small[f].mantissa);
	return (small[f].sign && (code >> magnitude & 1) ? -v : v);
}

/* A finite code near one: sign, exponent bias - 1 .. bias + 1, two
 * leading mantissa bits, picked by n. */
static uint32_t
pick(enum format f, unsigned n)
{
	unsigned exponent, mantissa, sign = n & 1;

	if (f == BF16 || f == TF32) {
		uint32_t bits = (sign << 31) | ((126u + (n >> 1) % 3) << 23) |
		    (((n >> 3) & 3u) << 21);
		return (f == BF16 ? bits >> 16 : bits | (n & 0x1fffu));
	}
	exponent = small[f].bias - 1 + (n >> 1) % 3;
	if (exponent == 0)
		exponent = 1;
	mantissa = ((n >> 3) & 3u) >> (small[f].mantissa < 2 ? 1 : 0);
	mantissa <<= small[f].mantissa - (small[f].mantissa < 2 ? 1 : 2);
	return (sign << (small[f].exponent + small[f].mantissa)) |
	    (exponent << small[f].mantissa) | mantissa;
}

/* PTX ISA 9.7.16.5: row and column of element i in lane. */
static void
a_place(const struct warp_case *c, unsigned lane, unsigned i, unsigned *r,
    unsigned *col)
{
	unsigned g = lane >> 2, t = lane & 3;

	switch (c->k) {
	case 8:
		if (c->a == TF32) {
			*r = g + 8 * (i & 1);
			*col = t + 4 * (i >> 1);
		} else {
			*r = g + 8 * (i >= 2);
			*col = t * 2 + (i & 1);
		}
		break;
	case 16:
		*r = g + 8 * (i == 2 || i == 3 || i == 6 || i == 7);
		*col = t * 2 + (i & 1) + 8 * (i >= 4);
		break;
	case 32:
		*r = g + 8 * !(i < 4 || (i >= 8 && i < 12));
		*col = t * 4 + (i & 3) + 16 * (i >= 8);
		break;
	default:
		*r = g + 8 * !(i < 8 || (i >= 16 && i < 24));
		*col = t * 8 + (i & 7) + 32 * (i >= 16);
	}
}

static unsigned
b_row(const struct warp_case *c, unsigned lane, unsigned i)
{
	unsigned t = lane & 3;

	switch (c->k) {
	case 8:
		return (c->b == TF32 ? t + 4 * i : t * 2 + i);
	case 16:
		return (t * 2 + (i & 1) + 8 * (i >= 2));
	case 32:
		return (t * 4 + (i & 3) + 16 * (i >= 4));
	default:
		return (t * 8 + (i & 7) + 32 * (i >= 8));
	}
}

static void
c_place(unsigned lane, unsigned i, unsigned *r, unsigned *col)
{
	*r = (lane >> 2) + 8 * (i >= 2);
	*col = (lane & 3) * 2 + (i & 1);
}

/* Distinct scales per row, column and chunk: UE8M0 2^-2 .. 2^2, UE4M3
 * 0.5 .. 3. */
static uint32_t
scale_word(const struct warp_case *c, unsigned lane, unsigned salt)
{
	static const uint8_t ue4m3[] = { 0x30, 0x38, 0x3c, 0x40, 0x44 };
	uint32_t word = 0;
	unsigned byte;

	for (byte = 0; byte < 4; byte++) {
		unsigned n = (lane * 3 + byte * 7 + salt) % 5;
		word |= (uint32_t)(c->scale == UE8M0 ? 125 + n : ue4m3[n]) << (8 * byte);
	}
	return (word);
}

/* The matrices: element codes of A (rows by k) and B (k by columns). */
struct operands {
	uint32_t a[ROWS][MAX_K], b[MAX_K][COLS];
	float sfa[ROWS][MAX_CHUNKS], sfb[MAX_CHUNKS][COLS];
};

/* Pack one lane's A, B, C and scale words per the fragment layouts. */
static void
fragments(const struct warp_case *c, const struct operands *o, unsigned lane,
    uint32_t *w)
{
	unsigned i, r, col, per = 32 / c->container;
	unsigned pad_a = c->a == E2M1 ? c->padding : 0;
	unsigned pad_b = c->b == E2M1 ? c->padding : 0;
	uint32_t mask = c->container == 32 ? UINT32_MAX : (1u << c->container) - 1;

	memset(w, 0, LANE_WORDS * sizeof(*w));
	for (i = 0; i < c->a_words * per; i++) {
		a_place(c, lane, i, &r, &col);
		w[i / per] |= ((o->a[r][col] << pad_a) & mask) << (i % per * c->container);
	}
	for (i = 0; i < c->b_words * per; i++)
		w[A_WORDS + i / per] |= ((o->b[b_row(c, lane, i)][lane >> 2] << pad_b) &
		    mask) << (i % per * c->container);
	for (i = 0; i < C_WORDS; i++) {
		float v = (float)((int)(lane % 7) - 3 + (int)i);
		memcpy(&w[A_WORDS + B_WORDS + i], &v, sizeof(v));
	}
	if (c->chunks) {
		w[SCALE_A_WORD] = scale_word(c, lane, 1);
		w[SCALE_B_WORD] = scale_word(c, lane, 2);
	}
}

/* 9.7.16.3, figures 46 to 48: thread 2 * thread-id-a + 1 of a quad scales
 * rows 0 to 7, thread 2 * thread-id-a rows 8 to 15; thread thread-id-b of
 * quad n scales column n; byte byte-id + j is chunk j. */
static void
scale_factors(const struct warp_case *c, const uint32_t *in, struct operands *o)
{
	unsigned r, col, j, lane;

	for (r = 0; r < ROWS; r++)
		for (j = 0; j < c->chunks; j++) {
			lane = 4 * (r % 8) + 2 * c->thread_a + (r < 8);
			o->sfa[r][j] = decode(c->scale, in[lane * LANE_WORDS + SCALE_A_WORD] >>
			    (8 * (c->byte_a + j)) & 0xff);
		}
	for (col = 0; col < COLS; col++)
		for (j = 0; j < c->chunks; j++) {
			lane = 4 * col + c->thread_b;
			o->sfb[j][col] = decode(c->scale, in[lane * LANE_WORDS + SCALE_B_WORD] >>
			    (8 * (c->byte_b + j)) & 0xff);
		}
}

/* D[r][col] = C + sum of the scaled products; exact for these inputs. */
static float
reference(const struct warp_case *c, const struct operands *o, unsigned r,
    unsigned col, float sum)
{
	unsigned k, j;

	for (k = 0; k < c->k; k++) {
		float x = decode(c->a, o->a[r][k]), y = decode(c->b, o->b[k][col]);

		if (c->chunks) {
			j = k * c->chunks / c->k;
			x *= o->sfa[r][j];
			y *= o->sfb[j][col];
		}
		sum += x * y;
	}
	return (sum);
}

static void
build(const struct warp_case *c, uint32_t *in, float *expect)
{
	static struct operands o;
	unsigned lane, i, r, col, k;

	for (r = 0; r < ROWS; r++)
		for (k = 0; k < c->k; k++)
			o.a[r][k] = pick(c->a, r * 5 + k * 3);
	for (k = 0; k < c->k; k++)
		for (col = 0; col < COLS; col++)
			o.b[k][col] = pick(c->b, k * 7 + col * 11 + 1);
	for (lane = 0; lane < WARP; lane++)
		fragments(c, &o, lane, in + lane * LANE_WORDS);
	scale_factors(c, in, &o);
	for (lane = 0; lane < WARP; lane++)
		for (i = 0; i < C_WORDS; i++) {
			float sum;

			c_place(lane, i, &r, &col);
			memcpy(&sum, &in[lane * LANE_WORDS + A_WORDS + B_WORDS + i], sizeof(sum));
			expect[lane * C_WORDS + i] = reference(c, &o, r, col, sum);
		}
}

static int
kernel_text(const struct warp_case *c, char *text, size_t size)
{
	const char *a = c->a_words == A_WORDS ? "{%a0,%a1,%a2,%a3}" : "{%a0,%a1}";
	const char *b = c->b_words == B_WORDS ? "{%b0,%b1}" : "{%b0}";
	char selectors[96] = "";
	int n;

	if (c->chunks)
		snprintf(selectors, sizeof(selectors), ",%%sa,{%u,%u},%%sb,{%u,%u}",
		    c->byte_a, c->thread_a, c->byte_b, c->thread_b);
	n = snprintf(text, size,
	    ".version 8.8\n.target sm_121a\n.address_size 64\n"
	    ".visible .entry probe(.param .u64 in, .param .u64 out) {\n"
	    ".reg .b64 %%rd; .reg .b64 %%ro; .reg .b64 %%off; .reg .b32 %%lane;\n"
	    ".reg .b32 %%a<4>; .reg .b32 %%b<2>; .reg .b32 %%c<4>; .reg .f32 %%d<4>;\n"
	    ".reg .b32 %%sa; .reg .b32 %%sb;\n"
	    "ld.param.u64 %%rd,[in]; ld.param.u64 %%ro,[out]; mov.u32 %%lane,%%tid.x;\n"
	    "mul.wide.u32 %%off,%%lane,%u; add.u64 %%rd,%%rd,%%off;\n"
	    "ld.global.b32 %%a0,[%%rd]; ld.global.b32 %%a1,[%%rd+4];"
	    "ld.global.b32 %%a2,[%%rd+8]; ld.global.b32 %%a3,[%%rd+12];\n"
	    "ld.global.b32 %%b0,[%%rd+16]; ld.global.b32 %%b1,[%%rd+20];\n"
	    "ld.global.b32 %%c0,[%%rd+24]; ld.global.b32 %%c1,[%%rd+28];"
	    "ld.global.b32 %%c2,[%%rd+32]; ld.global.b32 %%c3,[%%rd+36];\n"
	    "ld.global.b32 %%sa,[%%rd+40]; ld.global.b32 %%sb,[%%rd+44];\n"
	    "%s {%%d0,%%d1,%%d2,%%d3},%s,%s,{%%c0,%%c1,%%c2,%%c3}%s;\n"
	    "mul.wide.u32 %%off,%%lane,%u; add.u64 %%ro,%%ro,%%off;\n"
	    "st.global.f32 [%%ro],%%d0; st.global.f32 [%%ro+4],%%d1;"
	    "st.global.f32 [%%ro+8],%%d2; st.global.f32 [%%ro+12],%%d3; ret; }\n",
	    (unsigned)(LANE_WORDS * sizeof(uint32_t)), c->opcode, a, b, selectors,
	    (unsigned)(C_WORDS * sizeof(float)));
	return (n > 0 && (size_t)n < size ? 0 : -1);
}

void
warp_names(FILE *out)
{
	unsigned i;

	for (i = 0; i < sizeof(cases) / sizeof(*cases); i++)
		fprintf(out, "%s\n", cases[i].name);
}

int
warp_exercise(const char *name)
{
	static uint32_t in[WARP * LANE_WORDS];
	static float expect[WARP * C_WORDS], got[WARP * C_WORDS];
	const struct warp_case *c = NULL;
	char text[PTX_BYTES];
	CUcontext ctx;
	CUmodule module;
	CUfunction fn;
	CUdeviceptr din, dout;
	void *params[] = { &din, &dout };
	unsigned i, failed = 0;

	for (i = 0; i < sizeof(cases) / sizeof(*cases); i++)
		if (strcmp(name, cases[i].name) == 0)
			c = &cases[i];
	if (c == NULL)
		return (-1);
	build(c, in, expect);
	if (kernel_text(c, text, sizeof(text)) != 0)
		return (1);
	if (device_load(text, &ctx, &module, &fn) != 0)
		return (1);
	CHECK(cuMemAlloc(&din, sizeof(in)));
	CHECK(cuMemAlloc(&dout, sizeof(got)));
	CHECK(cuMemcpyHtoD(din, in, sizeof(in)));
	if (device_launch(fn, WARP, params) != 0)
		return (1);
	CHECK(cuMemcpyDtoH(got, dout, sizeof(got)));
	CHECK(cuMemFree(din));
	CHECK(cuMemFree(dout));
	if (device_unload(module, ctx) != 0)
		return (1);
	for (i = 0; i < WARP * C_WORDS; i++)
		if (memcmp(&got[i], &expect[i], sizeof(float)) != 0) {
			if (failed++ < 8)
				printf("%s lane %u element %u expected %a received %a\n",
				    name, i / C_WORDS, i % C_WORDS, (double)expect[i],
				    (double)got[i]);
		}
	printf("%s %u of %u elements differ\n", name, failed, WARP * C_WORDS);
	return (failed != 0);
}
