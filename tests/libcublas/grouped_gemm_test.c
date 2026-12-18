/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <assert.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <cublas_v2.h>

struct group_request {
	const cublasOperation_t *transa, *transb;
	const int *m, *n, *k;
	const void *alpha;
	const void *const *a;
	cudaDataType atype;
	const int *lda;
	const void *const *b;
	cudaDataType btype;
	const int *ldb;
	const void *beta;
	void *const *c;
	cudaDataType ctype;
	const int *ldc;
	int count;
	const int *sizes;
	cublasComputeType_t compute;
};

static cublasStatus_t
run(cublasHandle_t handle, struct group_request r)
{
	return cublasGemmGroupedBatchedEx(handle, r.transa, r.transb, r.m,
	    r.n, r.k, r.alpha, r.a, r.atype, r.lda, r.b, r.btype, r.ldb,
	    r.beta, r.c, r.ctype, r.ldc, r.count, r.sizes, r.compute);
}

enum { GROUPS = 2, GROUP_ONE_SIZE = 2, GROUP_TWO_SIZE = 1 };

static void
bad_arguments(cublasHandle_t handle, struct group_request valid)
{
	const int negative = -1;
	const int bad_count[GROUPS] = { 1, negative };
	const cublasOperation_t invalid_op = (cublasOperation_t)-1;
	const cublasOperation_t bad_op[GROUPS] = { CUBLAS_OP_N, invalid_op };
	const int bad_ld[GROUPS] = { 1, 0 };
	const int huge[GROUPS] = { 1, INT_MAX };
	const int empty[GROUPS] = { 0, 0 };
	const uintptr_t near_end = UINTPTR_MAX - GROUP_ONE_SIZE * sizeof(void *);

	assert(run(NULL, valid) == CUBLAS_STATUS_NOT_INITIALIZED);
#define BAD(field, invalid) do { \
	struct group_request bad = valid; \
	bad.field = invalid; \
	assert(run(handle, bad) == CUBLAS_STATUS_INVALID_VALUE); \
} while (0)
	BAD(transa, NULL);
	BAD(transb, NULL);
	BAD(m, NULL);
	BAD(n, NULL);
	BAD(k, NULL);
	BAD(alpha, NULL);
	BAD(a, NULL);
	BAD(b, NULL);
	BAD(c, NULL);
	BAD(lda, NULL);
	BAD(ldb, NULL);
	BAD(beta, NULL);
	BAD(ldc, NULL);
	BAD(sizes, NULL);
	BAD(count, negative);
	BAD(m, bad_count);
	BAD(n, bad_count);
	BAD(k, bad_count);
	BAD(sizes, bad_count);
	BAD(transa, bad_op);
	BAD(transb, bad_op);
	BAD(lda, bad_ld);
	BAD(ldb, bad_ld);
	BAD(ldc, bad_ld);
	BAD(m, (const int *)UINTPTR_MAX);
	BAD(alpha, (const void *)UINTPTR_MAX);
	BAD(a, (const void *const *)near_end);
	BAD(b, (const void *const *)near_end);
	BAD(c, (void *const *)near_end);
#undef BAD
	struct group_request large = valid;
	large.m = large.n = large.k = huge;
	large.lda = large.ldb = large.ldc = huge;
	assert(run(handle, large) == CUBLAS_STATUS_INVALID_VALUE);

	struct group_request no_work = valid;
	no_work.sizes = empty;
	no_work.a = no_work.b = NULL;
	no_work.c = NULL;
	assert(run(handle, no_work) == CUBLAS_STATUS_SUCCESS);
	no_work.count = 0;
	assert(run(handle, no_work) == CUBLAS_STATUS_SUCCESS);
	struct group_request bad_type = valid;
	bad_type.ctype = CUDA_R_8I;
	assert(run(handle, bad_type) == CUBLAS_STATUS_NOT_SUPPORTED);
	bad_type.ctype = CUDA_R_32F;
	bad_type.atype = bad_type.btype = CUDA_R_16F;
	assert(run(handle, bad_type) == CUBLAS_STATUS_NOT_SUPPORTED);
	bad_type.ctype = CUDA_R_16F;
	bad_type.compute = CUBLAS_COMPUTE_32F_PEDANTIC;
	assert(run(handle, bad_type) == CUBLAS_STATUS_NOT_SUPPORTED);
	bad_type.compute = CUBLAS_COMPUTE_32F_FAST_TF32;
	assert(run(handle, bad_type) == CUBLAS_STATUS_NOT_SUPPORTED);
	bad_type = valid;
	bad_type.compute = CUBLAS_COMPUTE_32F_FAST_16BF;
	assert(run(handle, bad_type) == CUBLAS_STATUS_NOT_SUPPORTED);
	bad_type.compute = CUBLAS_COMPUTE_64F;
	assert(run(handle, bad_type) == CUBLAS_STATUS_NOT_SUPPORTED);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(run(handle, valid) == CUBLAS_STATUS_NOT_SUPPORTED);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
}

static void
test_single_tuple(cublasHandle_t handle, cudaDataType type,
    cublasComputeType_t compute, const void *alpha, const void *beta,
    const void *a, const void *b, void *c)
{
	const cublasOperation_t op = CUBLAS_OP_N;
	const int one = 1;
	const void *left[] = { a }, *right[] = { b };
	void *out[] = { c };
	const struct group_request r = {
	    .transa = &op, .transb = &op, .m = &one, .n = &one, .k = &one,
	    .alpha = alpha, .a = left, .atype = type, .lda = &one,
	    .b = right, .btype = type, .ldb = &one, .beta = beta, .c = out,
	    .ctype = type, .ldc = &one, .count = one, .sizes = &one,
	    .compute = compute
	};

	assert(run(handle, r) == CUBLAS_STATUS_SUCCESS);
}

static void
test_storage_types(cublasHandle_t handle)
{
	enum {
		/* IEEE binary16 and bfloat16 encodings of 2, 3 and 12. */
		HALF_TWO = 0x4000, HALF_THREE = 0x4200, HALF_TWELVE = 0x4a00,
		BFLOAT_TWO = 0x4000, BFLOAT_THREE = 0x4040, BFLOAT_TWELVE = 0x4140
	};
	const uint16_t a_half = HALF_TWO, b_half = HALF_THREE;
	const uint16_t a_bfloat = BFLOAT_TWO, b_bfloat = BFLOAT_THREE;
	const float alpha = 2.0f, beta = 0.0f;
	const float fa = 2.0f, fb = 3.0f;
	const float expected = alpha * fa * fb;
	const double da = 1.0 + 0x1p-40, db = 3.0;
	const double dalpha = 2.0 + 0x1p-41, dbeta = 0.0;
	uint16_t half = 0, bfloat = 0;
	float f32 = 0.0f;
	double f64 = 0.0;

	test_single_tuple(handle, CUDA_R_16F, CUBLAS_COMPUTE_32F, &alpha,
	    &beta, &a_half, &b_half, &half);
	assert(half == HALF_TWELVE);
	test_single_tuple(handle, CUDA_R_16BF, CUBLAS_COMPUTE_32F, &alpha,
	    &beta, &a_bfloat, &b_bfloat, &bfloat);
	assert(bfloat == BFLOAT_TWELVE);
	test_single_tuple(handle, CUDA_R_32F, CUBLAS_COMPUTE_32F_PEDANTIC, &alpha,
	    &beta, &fa, &fb, &f32);
	assert(f32 == expected);
	f32 = 0.0f;
	test_single_tuple(handle, CUDA_R_32F, CUBLAS_COMPUTE_32F_FAST_TF32, &alpha,
	    &beta, &fa, &fb, &f32);
	assert(f32 == expected);
	test_single_tuple(handle, CUDA_R_64F, CUBLAS_COMPUTE_64F, &dalpha,
	    &dbeta, &da, &db, &f64);
	assert(f64 == dalpha * (da * db));
	f64 = 0.0;
	test_single_tuple(handle, CUDA_R_64F, CUBLAS_COMPUTE_64F_PEDANTIC, &dalpha,
	    &dbeta, &da, &db, &f64);
	assert(f64 == dalpha * (da * db));
}

int
main(void)
{
	const cublasOperation_t ops[GROUPS] = { CUBLAS_OP_N, CUBLAS_OP_T };
	const int one[GROUPS] = { 1, 1 }, lengths[GROUPS] = { 1, 2 };
	const int sizes[GROUPS] = { GROUP_ONE_SIZE, GROUP_TWO_SIZE };
	const float alpha[GROUPS] = { 1.0f, 2.0f }, beta[GROUPS] = { 0.0f, 1.0f };
	const float a0 = 2.0f, a1 = 3.0f, a2[] = { 4.0f, 5.0f };
	const float b0 = 7.0f, b1 = 8.0f, b2[] = { 6.0f, 7.0f };
	const void *a[] = { &a0, &a1, a2 }, *b[] = { &b0, &b1, b2 };
	float c0 = -1.0f, c1 = -1.0f, c2 = -1.0f;
	void *c[] = { &c0, &c1, &c2 };
	struct group_request r = {
		.transa = ops, .transb = ops, .m = one, .n = one, .k = lengths,
		.alpha = alpha, .a = a, .atype = CUDA_R_32F, .lda = lengths,
		.b = b, .btype = CUDA_R_32F, .ldb = one,
		.beta = beta, .c = c, .ctype = CUDA_R_32F, .ldc = one,
		.count = GROUPS, .sizes = sizes, .compute = CUBLAS_COMPUTE_32F,
	};
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	bad_arguments(handle, r);
	assert(c0 == -1.0f && c1 == -1.0f && c2 == -1.0f);
	assert(run(handle, r) == CUBLAS_STATUS_SUCCESS);
	assert(c0 == 14.0f && c1 == 24.0f && c2 == 117.0f);
	test_storage_types(handle);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return 0;
}
