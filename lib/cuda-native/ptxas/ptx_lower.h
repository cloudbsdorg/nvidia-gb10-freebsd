/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_PTX_LOWER_H
#define CUDA_NATIVE_PTX_LOWER_H

#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>

#define REGISTER_SIZE 256
enum { PAIR = 2, QUAD = 4 };
struct vector_access {
	bool load;
	unsigned count, stride;
	char address[REGISTER_SIZE], reg[QUAD][REGISTER_SIZE];
	const char *kind;
};
enum mma_input { MMA_S8, MMA_F16 };
struct mma_form {
	const char *op;
	enum mma_input input;
	unsigned outputs, blocks;
};
const struct mma_form *ptx_mma_form(const char *, const char *);
void ptx_unpack_half(FILE *, const char *, const char *, unsigned);
bool ptx_mma_fragments(FILE *, enum mma_input, const struct vector_access *,
    const struct vector_access *, const struct vector_access *,
    const struct vector_access *);

void ptx_count_leading(FILE *, unsigned);
const char *ptx_video(FILE *, const char *, const char *);
const char *ptx_fields(FILE *, const char *, const char *);
const char *ptx_register(const char *, const char *, char *, char);
const char *ptx_classify(FILE *, const char *, const char *);
const char *ptx_selection(FILE *, const char *, const char *);
const char *ptx_expand(FILE *, const char *, const char *);
bool ptx_lane(FILE *, const char *, const char *);
void ptx_transpose(FILE *, const char *, const char *);
void ptx_store_fragment(FILE *, unsigned, bool, const char *, const char *);
bool ptx_mixed_fma(FILE *, const char *, size_t, const char *, const char *,
    const char *, const char *);
void ptx_half_arithmetic(FILE *, const char *, bool, bool, const char *,
    const char *, const char *);
void ptx_mixed(FILE *, bool, bool, const char *, const char *, const char *);
void ptx_block_pair(FILE *, unsigned, bool, const char *, const char *,
    const char *);
void ptx_fp8(FILE *, bool, bool, const char *, const char *, const char *);
void ptx_pack(FILE *, bool, const char *, const char *, const char *);
void ptx_tf32(FILE *, const char *, const char *);
void ptx_extreme(FILE *, bool, bool, bool, const char *, const char *,
    const char *);
void ptx_funnel(FILE *, const char *, const char *, const char *, const char *, bool, bool);
bool ptx_permute(FILE *, const char *, size_t, const char *, const char *,
    const char *, const char *);
/* Expand one warp mma statement, or return NULL to leave it intact. */
const char *ptx_mma(FILE *, const char *, const char *);

/* Return owned compiler input, or NULL on allocation failure. */
char *ptx_lower(const char *, size_t, size_t *);

#endif
