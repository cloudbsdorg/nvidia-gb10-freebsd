/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLASLT_NARROW_H_
#define CUBLASLT_NARROW_H_

#include <stdbool.h>
#include <stddef.h>

#include <cublasLt.h>

#include "../gemm_cell.h"
#include "../gemm_math.h"

/* The input formats also identify the native algorithms. */
enum cblt_narrow_input { CBLT_INPUT_FP8, CBLT_INPUT_FP4, CBLT_INPUT_F16, CBLT_INPUT_BF16, CBLT_INPUT_COUNT };

/* The 16-bit floating inputs (16F, 16BF) are the wide algorithms: the cell of cublasGemmEx, one thread for each, the sum in single
 * precision in ascending order, split-K 1, no reduction scheme, no workspace. */
static inline CB_HD bool
cblt_input_is_wide(enum cblt_narrow_input input)
{
	return (input == CBLT_INPUT_F16 || input == CBLT_INPUT_BF16);
}

struct cblt_narrow_algo_info {
	enum cblt_narrow_input input;
	int32_t output;
	uint32_t split_k;
	bool bound;
};

/* CUDA's FP4 layout stores two E2M1 elements per byte and requires 16-byte
 * aligned bases, leading dimension strides, and scale tensors.
 */
enum {
	CBLT_FP4_ALIGNMENT = 16,
	CBLT_E2M1_PER_BYTE = 2,
	CBLT_E2M1_BITS = 4,
	CBLT_E2M1_SIGN = 0x08,
	CBLT_E2M1_EXP_SHIFT = 1,
	CBLT_E2M1_EXP_MASK = 0x03,
	CBLT_E2M1_FRAC_MASK = 0x01
};

/* The documented NVFP4 scale tile covers 128 output coordinates and
 * four 16-element blocks along the inner dimension.
 */
enum {
	CBLT_FP4_BLOCK_INNER = 16,
	CBLT_FP4_TILE_OUTER = 128,
	CBLT_FP4_TILE_SCALES_INNER = 4,
	CBLT_FP4_TILE_INNER = CBLT_FP4_TILE_SCALES_INNER * CBLT_FP4_BLOCK_INNER,
	CBLT_FP4_TILE_BYTES = CBLT_FP4_TILE_OUTER * CBLT_FP4_TILE_SCALES_INNER,
	CBLT_FP4_SCALE_GROUP = 32,
	CBLT_FP4_SCALE_ROW_BYTES =
	    CBLT_FP4_TILE_BYTES / CBLT_FP4_SCALE_GROUP
};

struct cblt_narrow_job {
	const uint8_t *a, *b;
	const void *c;
	void *d;
	const void *scale_a, *scale_b;
	const float *scale_c;
	size_t m, n, k, lda, ldb, ldc, ldd;
	float alpha, beta;
	/* POINTER_MODE_DEVICE: the scalars are read where the cell is computed, not copied when the call is made */
	const float *alpha_ptr, *beta_ptr;
	cublasOperation_t ta, tb;
	enum cb_dtype output;
	enum cblt_narrow_input input;
};

#ifdef __cplusplus
extern "C" {
#endif
bool cblt_narrow_output_supported(enum cblt_narrow_input input, int32_t output);
cublasLtMatmulAlgo_t cblt_narrow_algo_make(enum cblt_narrow_input input,
    int32_t output);
bool cblt_narrow_algo_read(const cublasLtMatmulAlgo_t *algo,
    struct cblt_narrow_algo_info *info);
cublasStatus_t cblt_narrow_device(const struct cblt_narrow_job *, cudaStream_t);
cublasStatus_t cblt_narrow_device_waves(const struct cblt_narrow_job *, float *);
#ifdef __cplusplus
}
#endif

/* E4M3 has a four-bit exponent with bias 7 and three fraction bits. */
enum {
	CBLT_E4M3_SIGN = 0x80,
	CBLT_E4M3_EXP_MASK = 0x0f,
	CBLT_E4M3_EXP_SHIFT = 3,
	CBLT_E4M3_EXP_BIAS = 7,
	CBLT_E4M3_MANT_MASK = 0x07,
	CBLT_E4M3_NAN = 0x7f
};

/* The least positive E4M3 subnormal has value 2^-9. */
#define CBLT_E4M3_SUBNORMAL_UNIT 0x1p-9f
/* Binary32 sign bit. */
#define CBLT_F32_SIGN UINT32_C(0x80000000)

static inline CB_HD float
cblt_e4m3_float(uint8_t byte)
{
	const uint32_t sign = (byte & CBLT_E4M3_SIGN) != 0 ?
	    CBLT_F32_SIGN : 0;
	const unsigned int exp =
	    (byte >> CBLT_E4M3_EXP_SHIFT) & CBLT_E4M3_EXP_MASK;
	const unsigned int mant = byte & CBLT_E4M3_MANT_MASK;
	float value;

	if (exp == 0) {
		value = (float)mant * CBLT_E4M3_SUBNORMAL_UNIT;
		return ((byte & CBLT_E4M3_SIGN) != 0 ? -value : value);
	}
	if ((byte & ~CBLT_E4M3_SIGN) == CBLT_E4M3_NAN)
		return (cb_bits_to_float(sign | CB_F32_INF | CB_F32_QUIET));
	return (cb_bits_to_float(sign |
	    ((exp + CB_F32_EXP_BIAS - CBLT_E4M3_EXP_BIAS) << CB_F32_MANT_BITS) |
	    (mant << (CB_F32_MANT_BITS - CBLT_E4M3_EXP_SHIFT))));
}

static inline CB_HD float
cblt_scale(const float *value)
{
	return (value == NULL ? 1.0f : *value);
}

static inline CB_HD float
cblt_fp8_product(const struct cblt_narrow_job *job, size_t row, size_t col)
{
	float sum = 0.0f;

	for (size_t p = 0; p < job->k; p++)
		sum += cblt_e4m3_float(job->a[row * job->lda + p]) *
		    cblt_e4m3_float(job->b[col * job->ldb + p]);
	return (sum * (job->alpha * cblt_scale((const float *)job->scale_a) *
	    cblt_scale((const float *)job->scale_b)));
}

static inline CB_HD float
cblt_e2m1_float(const uint8_t *packed, size_t index)
{
	const unsigned int shift = (index % CBLT_E2M1_PER_BYTE) * CBLT_E2M1_BITS;
	const unsigned int code = packed[index / CBLT_E2M1_PER_BYTE] >> shift;
	const unsigned int exp =
	    (code >> CBLT_E2M1_EXP_SHIFT) & CBLT_E2M1_EXP_MASK;
	const float frac = (code & CBLT_E2M1_FRAC_MASK) * 0.5f;
	const float magnitude = exp == 0 ? frac :
	    (float)(1u << (exp - 1)) * (1.0f + frac);

	return ((code & CBLT_E2M1_SIGN) != 0 ? -magnitude : magnitude);
}

static inline CB_HD size_t
cblt_fp4_k_tiles(size_t k)
{
	return (1 + (k - 1) / CBLT_FP4_TILE_INNER);
}

static inline CB_HD size_t
cblt_fp4_scale_index(size_t k_tiles, size_t outer, size_t p)
{
	const size_t tile = (outer / CBLT_FP4_TILE_OUTER) * k_tiles +
	    p / CBLT_FP4_TILE_INNER;
	const size_t tile_row = outer % CBLT_FP4_TILE_OUTER;
	const size_t block = (p / CBLT_FP4_BLOCK_INNER) %
	    CBLT_FP4_TILE_SCALES_INNER;

	return (tile * CBLT_FP4_TILE_BYTES +
	    (tile_row % CBLT_FP4_SCALE_GROUP) * CBLT_FP4_SCALE_ROW_BYTES +
	    (tile_row / CBLT_FP4_SCALE_GROUP) * CBLT_FP4_TILE_SCALES_INNER + block);
}

static inline CB_HD float
cblt_fp4_product(const struct cblt_narrow_job *job, size_t row, size_t col)
{
	const uint8_t *as = (const uint8_t *)job->scale_a;
	const uint8_t *bs = (const uint8_t *)job->scale_b;
	const uint8_t *a = job->a + row * (job->lda / CBLT_E2M1_PER_BYTE);
	const uint8_t *b = job->b + col * (job->ldb / CBLT_E2M1_PER_BYTE);
	const size_t k_tiles = cblt_fp4_k_tiles(job->k);
	float sum = 0.0f;

	for (size_t p = 0; p < job->k; p += CBLT_FP4_BLOCK_INNER) {
		const size_t remain = job->k - p;
		const size_t width = remain < CBLT_FP4_BLOCK_INNER ?
		    remain : CBLT_FP4_BLOCK_INNER;
		const float sa = cblt_e4m3_float(as[cblt_fp4_scale_index(k_tiles,
		    row, p)] & ~CBLT_E4M3_SIGN);
		const float sb = cblt_e4m3_float(bs[cblt_fp4_scale_index(k_tiles,
		    col, p)] & ~CBLT_E4M3_SIGN);
		float block_sum = 0.0f;

		for (size_t i = p; i < p + width; i++)
			block_sum += cblt_e2m1_float(a, i) * cblt_e2m1_float(b, i);
		sum += block_sum * (sa * sb);
	}
	return (sum);
}

static inline CB_HD void
cblt_wide_cell(const struct cblt_narrow_job *job, size_t row, size_t col)
{
	const float alpha = job->alpha_ptr != NULL ? *job->alpha_ptr : job->alpha;
	const float beta = job->beta_ptr != NULL ? *job->beta_ptr : job->beta;
	const int type = job->input == CBLT_INPUT_F16 ? CB_F16 : CB_BF16;
	struct cb_dims d;

	__builtin_memset(&d, 0, sizeof(d));
	d.ta = job->ta;
	d.tb = job->tb;
	d.k = (int)job->k;
	d.lda = (int)job->lda;
	d.ldb = (int)job->ldb;
	d.adt = d.bdt = type;
	d.cdt = job->output;
	d.alpha.real = alpha;
	d.beta.real = beta;
	const struct cb_operands m = { job->a, job->b, job->c, job->d };

	cb_gemm_cell_real(&d, &m, (int)row, (int)col,
	    (long long)(col * job->ldc + row), (long long)(col * job->ldd + row));
}

static inline CB_HD void
cblt_narrow_cell(const struct cblt_narrow_job *job, size_t row, size_t col)
{
	float product = 0.0f, addend = 0.0f;

	if (cblt_input_is_wide(job->input)) {
		cblt_wide_cell(job, row, col);
		return;
	}
	if (job->alpha != 0.0f)
		product = job->input == CBLT_INPUT_FP4 ?
		    job->alpha * cblt_fp4_product(job, row, col) :
		    cblt_fp8_product(job, row, col);
	if (job->beta != 0.0f)
		addend = job->beta * cblt_scale(job->scale_c) *
		    cb_load(job->c, job->output, col * job->ldc + row);
	cb_store(job->d, job->output, col * job->ldd + row, product + addend);
}

#endif
