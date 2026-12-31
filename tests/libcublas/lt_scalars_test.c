/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/*
 * lt_scalars_test.c: alpha and beta of the narrow cell (lt/cublaslt_narrow.h), the same code that the device kernels run, on the host: D = alpha * (A B)
 * + beta * C for the four inputs (FP8, FP4, F16, BF16), each with alpha and beta given by value, and for the two 16-bit inputs also by pointer (the
 * device pointer mode: the scalars are read where the cell is computed; the host backend reads the host addresses as they are).  The pairs are
 * (1,0), (0,1), (0,0), (2,3) and (0.5,-1): a zero alpha or beta must not read the product or C, and by pointer must equal by value.  FP4 and FP8 have
 * no pointer mode (cublasLtMatmul refuses it with NOT_SUPPORTED: narrow_desc_supported), so their pointers are NULL in the job.
 * The reference is computed here, in plain float arithmetic, from small integers that every format holds exactly: it does not call the cell.
 * What only a card can show (the narrow_matmul kernels reading the scalars once before their loops) is device/cublaslt_narrow.cu and the stage build.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lt/cublaslt_narrow.h"

enum { K = 2, FP4_K = 16, F16_ONE = 0x3c00, BF16_ONE = 0x3f80, E4M3_ONE = 0x38, E2M1_ONE_PAIR = 0x22, C_VALUE = 5, SCALE_ONE = 0x38 };

static int failures;

static void
expect(const char *what, float got, float want)
{
	if (got != want) {
		printf("FAIL %s: %g, expected %g\n", what, (double)got, (double)want);
		failures++;
	}
}

static const struct { float alpha, beta; } pairs[] = { { 1, 0 }, { 0, 1 }, { 0, 0 }, { 2, 3 }, { 0.5f, -1 } };

static float
reference(float alpha, float beta, float product)
{
	return (alpha * product + beta * C_VALUE);
}

static struct cblt_narrow_job
base_job(enum cblt_narrow_input input, size_t k, const void *a, const void *b, float *c, float *d)
{
	struct cblt_narrow_job job;

	memset(&job, 0, sizeof(job));
	job.a = a;
	job.b = b;
	job.c = c;
	job.d = d;
	job.m = job.n = 1;
	job.k = k;
	job.lda = job.ldb = k;
	job.ldc = job.ldd = 1;
	job.ta = CUBLAS_OP_T;
	job.tb = CUBLAS_OP_N;
	job.output = CB_F32;
	job.input = input;
	return (job);
}

static void
run(const char *name, struct cblt_narrow_job job, float product, bool by_pointer)
{
	for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
		float c = C_VALUE, d = -99.0f, alpha = pairs[i].alpha, beta = pairs[i].beta;
		char what[96];

		job.d = &d;
		job.c = &c;
		job.alpha = job.beta = by_pointer ? 12345.0f : 0.0f;
		job.alpha_ptr = job.beta_ptr = NULL;
		if (by_pointer) {
			job.alpha_ptr = &alpha;
			job.beta_ptr = &beta;
		} else {
			job.alpha = alpha;
			job.beta = beta;
		}
		cblt_narrow_cell(&job, 0, 0);
		snprintf(what, sizeof(what), "%s by %s, alpha %g beta %g", name, by_pointer ? "pointer" : "value", (double)alpha, (double)beta);
		expect(what, d, reference(alpha, beta, product));
	}
}

int
main(void)
{
	const uint16_t f16[K] = { F16_ONE, F16_ONE }, bf16[K] = { BF16_ONE, BF16_ONE };
	const uint8_t fp8[K] = { E4M3_ONE, E4M3_ONE };
	uint8_t fp4[FP4_K / CBLT_E2M1_PER_BYTE], scales[CBLT_FP4_TILE_BYTES];
	float c = 0, d = 0;

	memset(fp4, E2M1_ONE_PAIR, sizeof(fp4));
	memset(scales, SCALE_ONE, sizeof(scales));
	run("FP8", base_job(CBLT_INPUT_FP8, K, fp8, fp8, &c, &d), K, false);
	{
		struct cblt_narrow_job job = base_job(CBLT_INPUT_FP4, FP4_K, fp4, fp4, &c, &d);

		job.scale_a = job.scale_b = scales;
		run("FP4", job, FP4_K, false);
	}
	run("F16", base_job(CBLT_INPUT_F16, K, f16, f16, &c, &d), K, false);
	run("F16", base_job(CBLT_INPUT_F16, K, f16, f16, &c, &d), K, true);
	run("BF16", base_job(CBLT_INPUT_BF16, K, bf16, bf16, &c, &d), K, false);
	run("BF16", base_job(CBLT_INPUT_BF16, K, bf16, bf16, &c, &d), K, true);
	printf("%s: %d failed\n", failures ? "FAIL" : "ok", failures);
	return (failures != 0);
}
