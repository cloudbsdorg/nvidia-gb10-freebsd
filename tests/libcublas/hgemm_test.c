/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <cublas_v2.h>
#ifdef TEST_HGEMM_DEVICE
#include <cuda_runtime_api.h>
#endif

/* Exact IEEE binary16 encodings, independent of the library converters. */
enum {
	HALF_HALF = 0x3800,
	HALF_THREE_QUARTERS = 0x3a00,
	HALF_ONE = 0x3c00,
	HALF_ONE_AND_QUARTER = 0x3d00,
	HALF_ONE_AND_HALF = 0x3e00,
	HALF_TWO = 0x4000,
	HALF_TWO_AND_HALF = 0x4100,
	HALF_THREE = 0x4200,
	HALF_THREE_AND_HALF = 0x4300,
	HALF_FOUR = 0x4400,
	HALF_FOUR_AND_THREE_QUARTERS = 0x44c0,
	HALF_FIVE_AND_QUARTER = 0x4540,
	HALF_SIX = 0x4600,
	HALF_SIX_AND_HALF = 0x4680,
	HALF_SEVEN = 0x4700,
	HALF_SEVEN_AND_HALF = 0x4780,
	HALF_ELEVEN = 0x4980,
	HALF_NEGATIVE_HALF = 0xb800,
	HALF_NEGATIVE_ONE = 0xbc00,
	HALF_NEGATIVE_ONE_AND_HALF = 0xbe00,
	HALF_NEGATIVE_TWO = 0xc000,
	HALF_NEGATIVE_THREE = 0xc200,
	HALF_NEGATIVE_FIVE = 0xc500,
	HALF_NEGATIVE_SIX = 0xc600,
	HALF_PADDING = 0x7e00
};

enum {
	ROWS = 2,
	COLS = 2,
	INNER = 3,
	INPUT_LD = INNER + 1,
	OUTPUT_LD = ROWS + 1,
	INPUT_STRIDE = INPUT_LD * COLS + 1,
	OUTPUT_STRIDE = OUTPUT_LD * COLS + 1,
	BATCHES = 2,
	NEGATIVE_SIZE = -1
};

enum form { SINGLE, POINTERS, STRIDED, FORM_COUNT };

struct call {
	cublasHandle_t handle;
	cublasOperation_t ta, tb;
	int m, n, k, lda, ldb, ldc, count;
	const __half *alpha, *beta, *a, *b;
	__half *c;
	const __half *const *aa, *const *ba;
	__half *const *ca;
};

static cublasStatus_t
invoke(enum form form, const struct call *a)
{
	switch (form) {
	case SINGLE:
		return (cublasHgemm(a->handle, a->ta, a->tb, a->m, a->n, a->k,
		    a->alpha, a->a, a->lda, a->b, a->ldb, a->beta, a->c, a->ldc));
	case POINTERS:
		return (cublasHgemmBatched(a->handle, a->ta, a->tb, a->m, a->n,
		    a->k, a->alpha, a->aa, a->lda, a->ba, a->ldb, a->beta, a->ca,
		    a->ldc, a->count));
	case STRIDED:
		return (cublasHgemmStridedBatched(a->handle, a->ta, a->tb, a->m,
		    a->n, a->k, a->alpha, a->a, a->lda, INPUT_STRIDE, a->b,
		    a->ldb, INPUT_STRIDE, a->beta, a->c, a->ldc, OUTPUT_STRIDE,
		    a->count));
	case FORM_COUNT:
		break;
	}
	assert(!"unknown GEMM form");
	return (CUBLAS_STATUS_INVALID_VALUE);
}

struct test_buffer {
	const void *initial;
	size_t bytes;
	void *operand;
};

static void
prepare_buffers(struct test_buffer *buffers, size_t count, cudaStream_t stream)
{
	for (size_t i = 0; i < count; i++) {
		struct test_buffer *b = &buffers[i];
#ifdef TEST_HGEMM_DEVICE
		assert(cudaMalloc(&b->operand, b->bytes) == cudaSuccess);
		assert(cudaMemcpyAsync(b->operand, b->initial, b->bytes,
		    cudaMemcpyHostToDevice, stream) == cudaSuccess);
#else
		b->operand = (void *)b->initial;
		(void)stream;
#endif
	}
}

static void
finish_buffers(struct test_buffer *buffers, size_t count, cudaStream_t stream,
    size_t output, void *destination)
{
#ifdef TEST_HGEMM_DEVICE
	struct test_buffer *b = &buffers[output];

	assert(cudaMemcpyAsync(destination, b->operand, b->bytes,
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	for (size_t i = 0; i < count; i++)
		assert(cudaFree(buffers[i].operand) == cudaSuccess);
#else
	(void)buffers;
	(void)count;
	(void)stream;
	(void)output;
	(void)destination;
#endif
}

#define REJECT(member, value) do { \
	struct call bad = *good; \
	bad.member = (value); \
	assert(invoke(form, &bad) == CUBLAS_STATUS_INVALID_VALUE); \
} while (0)

static void
check_rejected(enum form form, const struct call *good)
{
	struct call bad_handle = *good;

	bad_handle.handle = NULL;
	assert(invoke(form, &bad_handle) == CUBLAS_STATUS_NOT_INITIALIZED);
	REJECT(ta, CUBLAS_OP_CONJG);
	REJECT(tb, CUBLAS_OP_CONJG);
	REJECT(m, NEGATIVE_SIZE);
	REJECT(n, NEGATIVE_SIZE);
	REJECT(k, NEGATIVE_SIZE);
	REJECT(lda, INNER - 1);
	REJECT(ldb, INNER - 1);
	REJECT(ldc, ROWS - 1);
	REJECT(alpha, NULL);
	REJECT(beta, NULL);
	if (form == POINTERS) {
		REJECT(aa, NULL);
		REJECT(ba, NULL);
		REJECT(ca, NULL);
	} else {
		REJECT(a, NULL);
		REJECT(b, NULL);
		REJECT(c, NULL);
	}
	if (form != SINGLE)
		REJECT(count, NEGATIVE_SIZE);
}

static void
check_empty(enum form form, const struct call *good)
{
	struct call empty = *good;

	empty.n = 0;
	assert(invoke(form, &empty) == CUBLAS_STATUS_SUCCESS);
	if (form != SINGLE) {
		empty = *good;
		empty.count = 0;
		assert(invoke(form, &empty) == CUBLAS_STATUS_SUCCESS);
	}
}

#undef REJECT

static void
check_output(enum form form, const uint16_t out[BATCHES][OUTPUT_STRIDE], bool fake)
{
	/* 0.5*A*B + 2*C for each pair of input matrices, by A then B batch.
	 * The second A is negated, and the second B is doubled.
	 */
	const uint16_t expected[BATCHES][BATCHES][COLS][ROWS] = {
		{
			{ { HALF_TWO_AND_HALF, HALF_FIVE_AND_QUARTER },
			    { HALF_SEVEN, HALF_ONE_AND_QUARTER } },
			{ { HALF_TWO, HALF_SEVEN_AND_HALF },
			    { HALF_ELEVEN, HALF_NEGATIVE_HALF } }
		}, {
			{ { HALF_THREE_AND_HALF, HALF_THREE_QUARTERS },
			    { HALF_NEGATIVE_ONE, HALF_FOUR_AND_THREE_QUARTERS } },
			{ { HALF_FOUR, HALF_NEGATIVE_ONE_AND_HALF },
			    { HALF_NEGATIVE_FIVE, HALF_SIX_AND_HALF } }
		}
	};

	for (size_t batch = 0; batch < BATCHES; batch++) {
		const size_t a_batch = form == POINTERS ? BATCHES - 1 - batch : batch;

		for (size_t i = 0; i < OUTPUT_STRIDE; i++) {
			const size_t row = i % OUTPUT_LD, col = i / OUTPUT_LD;
			uint16_t want = HALF_PADDING;

			if (row < ROWS && col < COLS)
				want = fake || (form == SINGLE && batch != 0) ?
				    HALF_ONE_AND_HALF : expected[a_batch][batch][col][row];
			assert(out[batch][i] == want);
		}
	}
}

static void
run_case(enum form form, cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const uint16_t alpha = HALF_HALF, beta = HALF_TWO;
	const uint16_t a[BATCHES][INPUT_STRIDE] = {
		{ HALF_ONE, HALF_TWO, HALF_NEGATIVE_ONE, HALF_PADDING,
		    HALF_HALF, HALF_ONE, HALF_TWO, HALF_PADDING, HALF_PADDING },
		{ HALF_NEGATIVE_ONE, HALF_NEGATIVE_TWO, HALF_ONE, HALF_PADDING,
		    HALF_NEGATIVE_HALF, HALF_NEGATIVE_ONE, HALF_NEGATIVE_TWO,
		    HALF_PADDING, HALF_PADDING }
	};
	const uint16_t b[BATCHES][INPUT_STRIDE] = {
		{ HALF_THREE, HALF_NEGATIVE_ONE, HALF_TWO, HALF_PADDING,
		    HALF_ONE, HALF_TWO, HALF_NEGATIVE_THREE, HALF_PADDING, HALF_PADDING },
		{ HALF_SIX, HALF_NEGATIVE_TWO, HALF_FOUR, HALF_PADDING,
		    HALF_TWO, HALF_FOUR, HALF_NEGATIVE_SIX, HALF_PADDING, HALF_PADDING }
	};
	uint16_t c[BATCHES][OUTPUT_STRIDE];
	enum { MATRIX_A, MATRIX_B, MATRIX_C, SCALAR_ALPHA, SCALAR_BETA };
	struct test_buffer values[] = {
		[MATRIX_A] = { .initial = a, .bytes = sizeof(a) },
		[MATRIX_B] = { .initial = b, .bytes = sizeof(b) },
		[MATRIX_C] = { .initial = c, .bytes = sizeof(c) },
		[SCALAR_ALPHA] = { .initial = &alpha, .bytes = sizeof(alpha) },
		[SCALAR_BETA] = { .initial = &beta, .bytes = sizeof(beta) }
	};
	const size_t value_count = sizeof(values) / sizeof(values[0]);

	for (size_t batch = 0; batch < BATCHES; batch++)
		for (size_t i = 0; i < OUTPUT_STRIDE; i++)
			c[batch][i] = i < OUTPUT_LD * COLS && i % OUTPUT_LD < ROWS ?
			    HALF_ONE_AND_HALF : HALF_PADDING;
	prepare_buffers(values, value_count, stream);

	const uint16_t *a_base = values[MATRIX_A].operand;
	const uint16_t *b_base = values[MATRIX_B].operand;
	uint16_t *c_base = values[MATRIX_C].operand;
	const __half *a_table[] = {
		(const void *)(a_base + INPUT_STRIDE), (const void *)a_base
	};
	const __half *b_table[] = {
		(const void *)b_base, (const void *)(b_base + INPUT_STRIDE)
	};
	__half *c_table[] = {
		(void *)c_base, (void *)(c_base + OUTPUT_STRIDE)
	};
	enum { TABLE_A, TABLE_B, TABLE_C };
	struct test_buffer tables[] = {
		[TABLE_A] = { .initial = a_table, .bytes = sizeof(a_table) },
		[TABLE_B] = { .initial = b_table, .bytes = sizeof(b_table) },
		[TABLE_C] = { .initial = c_table, .bytes = sizeof(c_table) }
	};
	const size_t table_count = sizeof(tables) / sizeof(tables[0]);
	struct call good = {
		.handle = handle, .ta = CUBLAS_OP_C, .tb = CUBLAS_OP_N,
		.m = ROWS, .n = COLS, .k = INNER, .lda = INPUT_LD, .ldb = INPUT_LD,
		.ldc = OUTPUT_LD, .count = BATCHES,
		.alpha = values[SCALAR_ALPHA].operand,
		.beta = values[SCALAR_BETA].operand,
		.a = values[MATRIX_A].operand, .b = values[MATRIX_B].operand,
		.c = values[MATRIX_C].operand
	};

	if (form == POINTERS) {
		prepare_buffers(tables, table_count, stream);
		good.aa = tables[TABLE_A].operand;
		good.ba = tables[TABLE_B].operand;
		good.ca = tables[TABLE_C].operand;
	}
	check_rejected(form, &good);
	check_empty(form, &good);
#ifndef TEST_HGEMM_DEVICE
	check_output(form, c, true);
#endif
	assert(invoke(form, &good) == CUBLAS_STATUS_SUCCESS);
	finish_buffers(values, value_count, stream, MATRIX_C, c);
#ifdef TEST_HGEMM_DEVICE
	if (form == POINTERS)
		for (size_t i = 0; i < table_count; i++)
			assert(cudaFree(tables[i].operand) == cudaSuccess);
#endif
	check_output(form, c, fake);
}

int
main(int argc, char **argv)
{
	const bool fake = argc > 1 && strcmp(argv[1], "fake") == 0;
	cudaStream_t stream = NULL;
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
#ifdef TEST_HGEMM_DEVICE
	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
#endif
	for (enum form form = SINGLE; form < FORM_COUNT; form++)
		run_case(form, handle, stream, fake);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
#ifdef TEST_HGEMM_DEVICE
	assert(cudaStreamDestroy(stream) == cudaSuccess);
#endif
}
