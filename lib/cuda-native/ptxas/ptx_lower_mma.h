/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptx_lower_mma.h - the shared types of the warp matrix multiply-accumulate
 * lowering: the parsed form of one mma instruction (ptx_lower_mma_parse.c
 * reads it) and the constants of its operands (ptx_lower_mma.c emits it).
 */
#ifndef PTX_LOWER_MMA_H
#define PTX_LOWER_MMA_H

#include <stdbool.h>
#include <stdio.h>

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
struct small_float {
	const char *name;
	unsigned exponent, mantissa, bias;
	bool sign;
	unsigned special;
};

/* The table of the formats (ptx_lower_mma_parse.c). */
extern const struct small_float mma_formats[ELEMENTS];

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

/* The parser of ptx_lower_mma_parse.c. */
const char *mma_blank(const char *p, const char *end);
const char *mma_expect(const char *p, const char *end, char ch);
const char *mma_reg(const char *p, const char *end, char *name);
const char *mma_vector(const char *p, const char *end,
    char (*names)[OPERAND_SIZE], unsigned n);
bool mma_distinct(char (*names)[OPERAND_SIZE], unsigned n);
const char *mma_selector(const char *p, const char *end, unsigned *byte,
    unsigned *thread);
bool mma_valid_scales(const struct mma *m, unsigned vec);
bool mma_opcode(const char **p, const char *end, struct mma *m, unsigned *vec,
    bool *scaled);
bool mma_form(struct mma *m);

#endif
