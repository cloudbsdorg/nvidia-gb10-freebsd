/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLASLT_FP8_H_
#define CUBLASLT_FP8_H_

#include <stddef.h>

#include <cublasLt.h>

#include "../gemm_math.h"

struct cblt_fp8_job {
	const uint8_t *a, *b;
	const void *c;
	void *d;
	const float *scale_a, *scale_b, *scale_c;
	size_t m, n, k, lda, ldb, ldc, ldd;
	float alpha, beta;
	enum cb_dtype output;
};

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cblt_fp8_device(const struct cblt_fp8_job *, cudaStream_t);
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

static inline CB_HD void
cblt_fp8_cell(const struct cblt_fp8_job *job, size_t row, size_t col)
{
	float product = 0.0f, addend = 0.0f;

	if (job->alpha != 0.0f) {
		for (size_t p = 0; p < job->k; p++)
			product += cblt_e4m3_float(job->a[row * job->lda + p]) *
			    cblt_e4m3_float(job->b[col * job->ldb + p]);
		product *= job->alpha * cblt_scale(job->scale_a) *
		    cblt_scale(job->scale_b);
	}
	if (job->beta != 0.0f)
		addend = job->beta * cblt_scale(job->scale_c) *
		    cb_load(job->c, job->output, col * job->ldc + row);
	cb_store(job->d, job->output, col * job->ldd + row, product + addend);
}

#endif
