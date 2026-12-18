/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "trsm_math.h"

static const size_t scalar_width[] = {
	[CB_TRSM_F32] = sizeof(float),
	[CB_TRSM_F64] = sizeof(double),
	[CB_TRSM_C32] = sizeof(cuComplex)
};

static const struct cb_trsm_batch single = { .count = 1 };

/* The generated ABI wrappers retain their typed arguments. */
struct trsm_request {
	cublasHandle_t handle;
	cublasSideMode_t side;
	cublasFillMode_t uplo;
	cublasOperation_t op;
	cublasDiagType_t diag;
	const void *alpha;
	const void *a;
	void *b;
	int m;
	int n;
	int lda;
	int ldb;
};

static bool
extent_fits(int rows, int cols, int ld, size_t width)
{
	const int64_t last = (int64_t)(cols - 1) * ld + (rows - 1);

	return (last < PTRDIFF_MAX / (int64_t)width);
}

static bool
modes_valid(cublasSideMode_t side, cublasFillMode_t uplo,
    cublasOperation_t op, cublasDiagType_t diag)
{
	return ((side == CUBLAS_SIDE_LEFT || side == CUBLAS_SIDE_RIGHT) &&
	    (uplo == CUBLAS_FILL_MODE_LOWER || uplo == CUBLAS_FILL_MODE_UPPER) &&
	    (op == CUBLAS_OP_N || op == CUBLAS_OP_T || op == CUBLAS_OP_C) &&
	    (diag == CUBLAS_DIAG_NON_UNIT || diag == CUBLAS_DIAG_UNIT));
}

static cublasStatus_t
trsm_host(const struct cb_trsm_job *job, bool zero)
{
	if (job->device_alpha != NULL)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	/* The host oracle can reject a missing member before any writes.
	 * Device tables are consumed on the stream. */
	for (int member = 0; member < job->batch.count; member++)
		if (trsm_member_b(job, member) == NULL ||
		    (!zero && trsm_member_a(job, member) == NULL))
			return (CUBLAS_STATUS_INVALID_VALUE);
	for (int member = 0; member < job->batch.count; member++)
		for (int rhs = 0; rhs < job->rhs_count; rhs++)
			cb_trsm_rhs_member(job, rhs, member);
	return (CUBLAS_STATUS_SUCCESS);
}

static cublasStatus_t
trsm_execute(cublasHandle_t handle, struct cb_trsm_job *job, const void *alpha,
    size_t width)
{
	const bool a_fits = extent_fits(job->order, job->order, job->lda, width);
	bool zero = false;

	job->stream = handle->stream;
	if (handle->pointer_mode == CUBLAS_POINTER_MODE_DEVICE) {
		/* The stream decides whether alpha is zero. Keep alpha and any
		 * unused A address untouched on the host. */
		if (!a_fits)
			return (CUBLAS_STATUS_INVALID_VALUE);
		job->device_alpha = alpha;
	} else {
		if (job->type == CB_TRSM_C32) {
			job->alpha.complex_f32 = *(const cuComplex *)alpha;
			zero = cb_c32_zero(job->alpha.complex_f32);
		} else {
			job->alpha.real = job->type == CB_TRSM_F32 ? *(const float *)alpha :
			    *(const double *)alpha;
			zero = job->alpha.real == 0.0;
		}
		if (!zero && (!a_fits || (job->batch.pointer_arrays ?
		    job->batch.a_array == NULL : job->a == NULL)))
			return (CUBLAS_STATUS_INVALID_VALUE);
	}
	if (handle->backend == &cb_backend_host)
		return (trsm_host(job, zero));
#ifdef CB_HAVE_DEVICE
	return (cb_device_trsm(job));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

static bool
dimensions_valid(int m, int n, int lda, int ldb, int order)
{
	return (m >= 0 && n >= 0 && lda >= 1 && lda >= order &&
	    ldb >= 1 && ldb >= m);
}

static cublasStatus_t
trsm(const struct trsm_request *request, enum cb_trsm_type type,
    struct cb_trsm_batch batch)
{
	cublasHandle_t handle = request->handle;
	const bool left = request->side == CUBLAS_SIDE_LEFT;
	const bool transpose = left ? request->op != CUBLAS_OP_N : request->op == CUBLAS_OP_N;
	const bool upper = (request->uplo == CUBLAS_FILL_MODE_UPPER) != transpose;
	const int order = left ? request->m : request->n;
	const size_t width = scalar_width[type];
	struct cb_trsm_job job = {
		.a = request->a,
		.b = request->b,
		.lda = request->lda,
		.order = order,
		.rhs_count = left ? request->n : request->m,
		.rhs_stride = left ? request->ldb : 1,
		.vector_stride = left ? 1 : request->ldb,
		.type = type,
		.a_transposed = transpose,
		.conjugate = request->op == CUBLAS_OP_C,
		.forward = !upper,
		.unit = request->diag == CUBLAS_DIAG_UNIT,
		.batch = batch
	};

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!modes_valid(request->side, request->uplo, request->op,
	    request->diag) ||
	    !dimensions_valid(request->m, request->n, request->lda,
	    request->ldb, order) ||
	    request->alpha == NULL || batch.count < 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (request->m == 0 || request->n == 0 || batch.count == 0)
		return (CUBLAS_STATUS_SUCCESS);
	if ((batch.pointer_arrays ? batch.b_array == NULL : request->b == NULL) ||
	    !extent_fits(request->m, request->n, request->ldb, width))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (trsm_execute(handle, &job, request->alpha, width));
}

#define TRSM_COMMON_FIELDS(args)                                            \
	.handle = (args)->handle, .side = (args)->side, .uplo = (args)->uplo, \
	.op = (args)->trans, .diag = (args)->diag, .alpha = (args)->alpha,  \
	.m = (args)->m, .n = (args)->n, .lda = (args)->lda, .ldb = (args)->ldb

#define TRSM_DIRECT_FIELDS(args)                                            \
	TRSM_COMMON_FIELDS(args), .a = (args)->A, .b = (args)->B

#define TRSM_SCALAR_ENTRY(name, type)                                      \
cublasStatus_t                                                             \
cb_impl_ ## name(const struct cb_args_ ## name *args)                      \
{                                                                          \
	const struct trsm_request request = { TRSM_DIRECT_FIELDS(args) };  \
                                                                           \
	return (trsm(&request, type, single));                             \
}

TRSM_SCALAR_ENTRY(cublasStrsm_v2, CB_TRSM_F32)
TRSM_SCALAR_ENTRY(cublasDtrsm_v2, CB_TRSM_F64)
TRSM_SCALAR_ENTRY(cublasCtrsm_v2, CB_TRSM_C32)

#undef TRSM_SCALAR_ENTRY

cublasStatus_t
cb_impl_cublasDtrsmBatched(const struct cb_args_cublasDtrsmBatched *args)
{
	const struct trsm_request request = { TRSM_COMMON_FIELDS(args) };
	const struct cb_trsm_batch batch = {
		.a_array = args->Aarray,
		.b_array = args->Barray,
		.count = args->batchCount,
		.pointer_arrays = true
	};

	return (trsm(&request, CB_TRSM_F64, batch));
}

cublasStatus_t
cb_impl_cublasCtrsmBatched(const struct cb_args_cublasCtrsmBatched *args)
{
	const struct trsm_request request = { TRSM_COMMON_FIELDS(args) };
	const struct cb_trsm_batch batch = {
		.a_array = args->Aarray,
		.b_array = args->Barray,
		.count = args->batchCount,
		.pointer_arrays = true
	};

	return (trsm(&request, CB_TRSM_C32, batch));
}

#undef TRSM_DIRECT_FIELDS
#undef TRSM_COMMON_FIELDS
