/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The cuBLASLt cases of cublas-conf (the handle, the descriptors, the
 * layouts and the preference) and the entry points the library declares and
 * refuses: the triangular solve, the heuristic search and the matmul.
 */
#include <stdint.h>
#include <string.h>

#include "conf.h"

#define LAYOUT_ROWS 4
#define LAYOUT_COLS 5
#define NO_SUCH_ATTR 9999
#define SENTINEL 0x7777

#define FN(id, type) ((type)ctx->fn[id])

typedef cublasStatus_t (*lt_create_fn)(cublasLtHandle_t *);
typedef cublasStatus_t (*lt_destroy_fn)(cublasLtHandle_t);
typedef cublasStatus_t (*desc_create_fn)(cublasLtMatmulDesc_t *,
    cublasComputeType_t, cudaDataType_t);
typedef cublasStatus_t (*desc_destroy_fn)(cublasLtMatmulDesc_t);
typedef cublasStatus_t (*desc_set_fn)(cublasLtMatmulDesc_t, int, const void *,
    size_t);
typedef cublasStatus_t (*layout_create_fn)(cublasLtMatrixLayout_t *,
    cudaDataType, uint64_t, uint64_t, int64_t);
typedef cublasStatus_t (*layout_destroy_fn)(cublasLtMatrixLayout_t);
typedef cublasStatus_t (*pref_create_fn)(cublasLtMatmulPreference_t *);
typedef cublasStatus_t (*pref_destroy_fn)(cublasLtMatmulPreference_t);

static void
run_handle(conf_ctx *ctx)
{
	cublasLtHandle_t lt = NULL;

	conf_expect(ctx, E_LT_CREATE, FN(E_LT_CREATE, lt_create_fn)(NULL),
	    CUBLAS_STATUS_INVALID_VALUE, "create with a null result");
	conf_expect(ctx, E_LT_CREATE, FN(E_LT_CREATE, lt_create_fn)(&lt),
	    CUBLAS_STATUS_SUCCESS, "create");
	conf_record(ctx, E_LT_CREATE, lt != NULL, "create gave a null handle");
	conf_expect(ctx, E_LT_DESTROY, FN(E_LT_DESTROY, lt_destroy_fn)(NULL),
	    CUBLAS_STATUS_NOT_INITIALIZED, "destroy of a null handle");
	conf_expect(ctx, E_LT_DESTROY, FN(E_LT_DESTROY, lt_destroy_fn)(lt),
	    CUBLAS_STATUS_SUCCESS, "destroy");
}

/* One attribute call: the attribute, the value and its size, the status
 * wanted, and whether the object is passed as null. */
typedef struct set_case {
	int attr;
	const void *buf;
	size_t size;
	cublasStatus_t want;
	int null_object;
	const char *what;
} set_case;

static void
run_sets(conf_ctx *ctx, int entry, void *setter, void *object,
    const set_case *cases, int count)
{
	desc_set_fn set = setter;
	int i;

	for (i = 0; i < count; i++)
		conf_expect(ctx, entry, set(cases[i].null_object ? NULL : object,
		    cases[i].attr, cases[i].buf, cases[i].size), cases[i].want,
		    cases[i].what);
}

static void
run_desc(conf_ctx *ctx)
{
	cublasLtMatmulDesc_t d = NULL;
	int trans = CUBLAS_OP_T;
	void *ptr = &trans;
	const set_case sets[] = {
		{ CUBLASLT_MATMUL_DESC_TRANSA, &trans, sizeof(trans),
		    CUBLAS_STATUS_SUCCESS, 0, "set TRANSA" },
		{ CUBLASLT_MATMUL_DESC_B_SCALE_POINTER, &ptr, sizeof(ptr),
		    CUBLAS_STATUS_SUCCESS, 0, "set a scale pointer" },
		{ CUBLASLT_MATMUL_DESC_TRANSA, &trans, 1,
		    CUBLAS_STATUS_INVALID_VALUE, 0, "TRANSA of one byte" },
		{ CUBLASLT_MATMUL_DESC_TRANSA, NULL, sizeof(trans),
		    CUBLAS_STATUS_INVALID_VALUE, 0, "null value" },
		{ NO_SUCH_ATTR, &trans, sizeof(trans),
		    CUBLAS_STATUS_INVALID_VALUE, 0, "unknown attribute" },
		{ CUBLASLT_MATMUL_DESC_TRANSA, &trans, sizeof(trans),
		    CUBLAS_STATUS_INVALID_VALUE, 1, "null descriptor" }
	};

	conf_expect(ctx, E_LT_DESC_CREATE, FN(E_LT_DESC_CREATE,
	    desc_create_fn)(NULL, CUBLAS_COMPUTE_32F, CUDA_R_32F),
	    CUBLAS_STATUS_INVALID_VALUE, "create with a null result");
	conf_expect(ctx, E_LT_DESC_CREATE, FN(E_LT_DESC_CREATE,
	    desc_create_fn)(&d, CUBLAS_COMPUTE_32F, CUDA_R_32F),
	    CUBLAS_STATUS_SUCCESS, "create");
	conf_record(ctx, E_LT_DESC_CREATE, d != NULL, "create gave null");
	run_sets(ctx, E_LT_DESC_SET, ctx->fn[E_LT_DESC_SET], d, sets,
	    (int)(sizeof(sets) / sizeof(sets[0])));
	conf_expect(ctx, E_LT_DESC_DESTROY, FN(E_LT_DESC_DESTROY,
	    desc_destroy_fn)(NULL), CUBLAS_STATUS_INVALID_VALUE,
	    "destroy of a null descriptor");
	conf_expect(ctx, E_LT_DESC_DESTROY, FN(E_LT_DESC_DESTROY,
	    desc_destroy_fn)(d), CUBLAS_STATUS_SUCCESS, "destroy");
}

static void
run_layout(conf_ctx *ctx)
{
	cublasLtMatrixLayout_t l = NULL, row_major = NULL;
	int32_t count = 3;
	int64_t stride = 20;
	const set_case sets[] = {
		{ CUBLASLT_MATRIX_LAYOUT_BATCH_COUNT, &count, sizeof(count),
		    CUBLAS_STATUS_SUCCESS, 0, "set the batch count" },
		{ CUBLASLT_MATRIX_LAYOUT_STRIDED_BATCH_OFFSET, &stride,
		    sizeof(stride), CUBLAS_STATUS_SUCCESS, 0,
		    "set the batch stride" },
		{ CUBLASLT_MATRIX_LAYOUT_BATCH_COUNT, &count, 1,
		    CUBLAS_STATUS_INVALID_VALUE, 0, "a batch count of one byte" },
		{ NO_SUCH_ATTR, &count, sizeof(count),
		    CUBLAS_STATUS_INVALID_VALUE, 0, "unknown attribute" },
		{ CUBLASLT_MATRIX_LAYOUT_BATCH_COUNT, &count, sizeof(count),
		    CUBLAS_STATUS_INVALID_VALUE, 1, "null layout" }
	};
	layout_create_fn create = ctx->fn[E_LT_LAYOUT_CREATE];

	conf_expect(ctx, E_LT_LAYOUT_CREATE, create(NULL, CUDA_R_32F,
	    LAYOUT_ROWS, LAYOUT_COLS, LAYOUT_ROWS),
	    CUBLAS_STATUS_INVALID_VALUE, "null result");
	conf_expect(ctx, E_LT_LAYOUT_CREATE, create(&row_major, CUDA_R_32F,
	    LAYOUT_ROWS, LAYOUT_COLS, -1), CUBLAS_STATUS_INVALID_VALUE,
	    "a negative leading dimension");
	conf_expect(ctx, E_LT_LAYOUT_CREATE, create(&row_major,
	    CUDA_R_8F_E4M3, LAYOUT_COLS, LAYOUT_ROWS, LAYOUT_ROWS),
	    CUBLAS_STATUS_SUCCESS, "a layout whose ld is below its rows (row-major)");
	conf_expect(ctx, E_LT_LAYOUT_DESTROY, FN(E_LT_LAYOUT_DESTROY,
	    layout_destroy_fn)(row_major), CUBLAS_STATUS_SUCCESS,
	    "destroy the row-major layout");
	conf_expect(ctx, E_LT_LAYOUT_CREATE, create(&l, CUDA_R_8F_E4M3,
	    LAYOUT_ROWS, LAYOUT_COLS, LAYOUT_ROWS), CUBLAS_STATUS_SUCCESS,
	    "create");
	run_sets(ctx, E_LT_LAYOUT_SET, ctx->fn[E_LT_LAYOUT_SET], l, sets,
	    (int)(sizeof(sets) / sizeof(sets[0])));
	conf_expect(ctx, E_LT_LAYOUT_DESTROY, FN(E_LT_LAYOUT_DESTROY,
	    layout_destroy_fn)(NULL), CUBLAS_STATUS_INVALID_VALUE,
	    "destroy of a null layout");
	conf_expect(ctx, E_LT_LAYOUT_DESTROY, FN(E_LT_LAYOUT_DESTROY,
	    layout_destroy_fn)(l), CUBLAS_STATUS_SUCCESS, "destroy");
}

static void
run_pref(conf_ctx *ctx)
{
	cublasLtMatmulPreference_t p = NULL;

	conf_expect(ctx, E_LT_PREF_CREATE, FN(E_LT_PREF_CREATE,
	    pref_create_fn)(NULL), CUBLAS_STATUS_INVALID_VALUE, "null result");
	conf_expect(ctx, E_LT_PREF_CREATE, FN(E_LT_PREF_CREATE,
	    pref_create_fn)(&p), CUBLAS_STATUS_SUCCESS, "create");
	conf_expect(ctx, E_LT_PREF_DESTROY, FN(E_LT_PREF_DESTROY,
	    pref_destroy_fn)(NULL), CUBLAS_STATUS_INVALID_VALUE,
	    "destroy of a null preference");
	conf_expect(ctx, E_LT_PREF_DESTROY, FN(E_LT_PREF_DESTROY,
	    pref_destroy_fn)(p), CUBLAS_STATUS_SUCCESS, "destroy");
}

void
conf_run_lt(conf_ctx *ctx)
{
	run_handle(ctx);
	run_desc(ctx);
	run_layout(ctx);
	run_pref(ctx);
}

/* The matrices of the refused calls: an input and an output holding a
 * sentinel, and one-element pointer arrays over them. */
typedef struct refusal {
	void *in, *out, *in_table, *out_table;
	float alpha, sentinel;
} refusal;

static void
refusal_make(const conf_ctx *ctx, refusal *r)
{
	float one = 1.0f;
	void *in_h[1], *out_h[1];

	r->alpha = 1.0f;
	r->sentinel = SENTINEL;
	r->in = ctx->mem.alloc(sizeof(float));
	r->out = ctx->mem.alloc(sizeof(float));
	ctx->mem.put(r->in, &one, sizeof(one));
	ctx->mem.put(r->out, &r->sentinel, sizeof(r->sentinel));
	in_h[0] = r->in;
	out_h[0] = r->out;
	r->in_table = ctx->mem.alloc(sizeof(in_h));
	r->out_table = ctx->mem.alloc(sizeof(out_h));
	ctx->mem.put(r->in_table, in_h, sizeof(in_h));
	ctx->mem.put(r->out_table, out_h, sizeof(out_h));
}

static void
refusal_free(const conf_ctx *ctx, refusal *r)
{
	ctx->mem.release(r->in);
	ctx->mem.release(r->out);
	ctx->mem.release(r->in_table);
	ctx->mem.release(r->out_table);
}

/* Whether the output still holds the sentinel. */
static int
refusal_untouched(const conf_ctx *ctx, const refusal *r)
{
	float back = 0;

	ctx->mem.get(&back, r->out, sizeof(back));
	return (back == r->sentinel);
}

typedef cublasStatus_t (*strsm_fn)(cublasHandle_t, int, int, int, int, int,
    int, const float *, const float *const *, int, float *const *, int, int);

static void
refused_strsm(conf_ctx *ctx, const refusal *r)
{
	strsm_fn fn = ctx->fn[E_STRSM];
	const float *const *a = r->in_table;
	float *const *b = r->out_table;
	cublasStatus_t st;

	st = fn(ctx->handle, CUBLAS_SIDE_RIGHT, CUBLAS_FILL_MODE_UPPER,
	    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, 1, 1, &r->alpha, a, 1, b, 1, 1);
	conf_record(ctx, E_STRSM, st == CUBLAS_STATUS_NOT_SUPPORTED &&
	    refusal_untouched(ctx, r), "status %s (%d), want %s and no write",
	    conf_status_name(st), (int)st,
	    conf_status_name(CUBLAS_STATUS_NOT_SUPPORTED));
	st = fn(NULL, CUBLAS_SIDE_RIGHT, CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_N,
	    CUBLAS_DIAG_NON_UNIT, 1, 1, &r->alpha, a, 1, b, 1, 1);
	conf_expect(ctx, E_STRSM, st, CUBLAS_STATUS_NOT_INITIALIZED,
	    "null handle");
}

typedef cublasStatus_t (*heuristic_fn)(cublasLtHandle_t, cublasLtMatmulDesc_t,
    cublasLtMatrixLayout_t, cublasLtMatrixLayout_t, cublasLtMatrixLayout_t,
    cublasLtMatrixLayout_t, cublasLtMatmulPreference_t, int,
    cublasLtMatmulHeuristicResult_t *, int *);
typedef cublasStatus_t (*matmul_fn)(cublasLtHandle_t, cublasLtMatmulDesc_t,
    const void *, const void *, cublasLtMatrixLayout_t, const void *,
    cublasLtMatrixLayout_t, const void *, const void *,
    cublasLtMatrixLayout_t, void *, cublasLtMatrixLayout_t,
    const cublasLtMatmulAlgo_t *, void *, size_t, cudaStream_t);

/* The objects the search and the matmul are given. */
typedef struct lt_objects {
	cublasLtHandle_t lt;
	cublasLtMatmulDesc_t d;
	cublasLtMatrixLayout_t l;
	cublasLtMatmulPreference_t p;
} lt_objects;

static void
refused_lt(conf_ctx *ctx, const refusal *r, const lt_objects *o)
{
	cublasLtMatmulHeuristicResult_t result;
	heuristic_fn search = ctx->fn[E_LT_HEURISTIC];
	matmul_fn matmul = ctx->fn[E_LT_MATMUL];
	int returned = SENTINEL;
	cublasStatus_t st;

	memset(&result, 0, sizeof(result));
	st = search(o->lt, o->d, o->l, o->l, o->l, o->l, o->p, 1, &result,
	    &returned);
	conf_record(ctx, E_LT_HEURISTIC, st == CUBLAS_STATUS_NOT_SUPPORTED &&
	    returned == 0, "status %s (%d), returned %d, want %s and 0",
	    conf_status_name(st), (int)st, returned,
	    conf_status_name(CUBLAS_STATUS_NOT_SUPPORTED));
	st = search(o->lt, o->d, o->l, o->l, o->l, o->l, o->p, 1, &result,
	    NULL);
	conf_expect(ctx, E_LT_HEURISTIC, st, CUBLAS_STATUS_INVALID_VALUE,
	    "a null count");
	st = matmul(o->lt, o->d, &r->alpha, r->in, o->l, r->in, o->l, &r->alpha,
	    r->out, o->l, r->out, o->l, &result.algo, NULL, 0, NULL);
	conf_record(ctx, E_LT_MATMUL, st == CUBLAS_STATUS_NOT_SUPPORTED &&
	    refusal_untouched(ctx, r), "status %s (%d), want %s and no write",
	    conf_status_name(st), (int)st,
	    conf_status_name(CUBLAS_STATUS_NOT_SUPPORTED));
}

/* The entry points the library refuses: the answer is NOT_SUPPORTED, the
 * output stays as it was, and the search returns no algorithm. */
void
conf_run_refused(conf_ctx *ctx)
{
	lt_objects o = { NULL, NULL, NULL, NULL };
	refusal r;

	refusal_make(ctx, &r);
	refused_strsm(ctx, &r);
	FN(E_LT_CREATE, lt_create_fn)(&o.lt);
	FN(E_LT_DESC_CREATE, desc_create_fn)(&o.d, CUBLAS_COMPUTE_32F,
	    CUDA_R_32F);
	FN(E_LT_LAYOUT_CREATE, layout_create_fn)(&o.l, CUDA_R_32F, 1, 1, 1);
	FN(E_LT_PREF_CREATE, pref_create_fn)(&o.p);
	refused_lt(ctx, &r, &o);
	FN(E_LT_PREF_DESTROY, pref_destroy_fn)(o.p);
	FN(E_LT_LAYOUT_DESTROY, layout_destroy_fn)(o.l);
	FN(E_LT_DESC_DESTROY, desc_destroy_fn)(o.d);
	FN(E_LT_DESTROY, lt_destroy_fn)(o.lt);
	refusal_free(ctx, &r);
}
