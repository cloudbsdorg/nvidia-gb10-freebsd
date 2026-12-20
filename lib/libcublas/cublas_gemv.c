/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <string.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_gemv.h"
#include "cublas_internal.h"
#include "gemv_math.h"

/* The public forms unpack into one request before sharing validation. */
struct gemv_request {
	cublasHandle_t handle;
	cublasOperation_t op;
	const void *alpha;
	const void *a;
	const void *x;
	const void *beta;
	void *y;
	int m;
	int n;
	int lda;
	int incx;
	int incy;
};

static const size_t scalar_width[] = {
	[CB_GEMV_F32] = sizeof(float),
	[CB_GEMV_F64] = sizeof(double),
	[CB_GEMV_C32] = sizeof(cuComplex),
	[CB_GEMV_C64] = sizeof(cuDoubleComplex)
};

static const struct cb_gemv_batch single = {
	.count = 1,
	.form = CB_GEMV_SINGLE
};

static int64_t
vector_last(int length, int inc)
{
	const int64_t step = inc;

	return ((length - 1) * (step < 0 ? -step : step));
}

/* Constrain the last member's extreme offset before scaling the stride.
 * A negative stride moves its minimum away from the first member; the
 * maximum stays at the first member's final element. */
static bool
batch_byte_stride(int64_t *stride, int64_t last, int count, size_t width)
{
	const int64_t max_element = PTRDIFF_MAX / (int64_t)width - 1;
	int64_t bound;

	if (count == 1) {
		*stride = 0;
		return (true);
	}
	bound = (max_element - (*stride > 0 ? last : 0)) / (count - 1);
	if (*stride > bound || *stride < -bound)
		return (false);
	*stride *= (int64_t)width;
	return (true);
}

static bool
batch_layout_valid(struct cb_gemv_job *job, int64_t matrix_last,
    int64_t x_last, int64_t y_last, size_t width)
{
	struct cb_gemv_batch *batch = &job->batch;

	if (batch->form == CB_GEMV_POINTERS)
		return (batch->a_array != NULL && batch->x_array != NULL &&
		    batch->y_array != NULL);
	if (job->a == NULL || job->x == NULL || job->y == NULL)
		return (false);
	if (batch->form == CB_GEMV_STRIDED)
		return (batch_byte_stride(&batch->stride_a, matrix_last,
		    batch->count, width) &&
		    batch_byte_stride(&batch->stride_x, x_last, batch->count, width) &&
		    batch_byte_stride(&batch->stride_y, y_last, batch->count, width));
	return (true);
}

static bool
gemv_shape_valid(cublasOperation_t op, int m, int n, int lda, int incx,
    int incy)
{
	return ((op == CUBLAS_OP_N || op == CUBLAS_OP_T || op == CUBLAS_OP_C) &&
	    m >= 0 && n >= 0 && lda >= 1 && lda >= m && incx != 0 && incy != 0);
}

static bool
gemv_batch_valid(const struct cb_gemv_batch *batch)
{
	return (batch->count >= 0 && (batch->form != CB_GEMV_STRIDED ||
	    (batch->stride_a != 0 && batch->stride_x != 0 &&
	    batch->stride_y != 0)));
}

static bool
gemv_layout(struct cb_gemv_job *job, cublasOperation_t op, int m, int n,
    int lda, size_t width)
{
	const bool transpose = op != CUBLAS_OP_N;
	const int64_t element_limit = PTRDIFF_MAX / (int64_t)width;
	const int64_t matrix_last = (int64_t)(n - 1) * lda + (m - 1);
	int64_t x_last, y_last;

	job->outputs = transpose ? n : m;
	job->inner = transpose ? m : n;
	job->a_row_stride = transpose ? lda : 1;
	job->a_inner_stride = transpose ? 1 : lda;
	x_last = vector_last(job->inner, job->incx);
	y_last = vector_last(job->outputs, job->incy);
	if (matrix_last >= element_limit || x_last >= element_limit ||
	    y_last >= element_limit)
		return (false);
	job->x_start = job->incx < 0 ? x_last : 0;
	job->y_start = job->incy < 0 ? y_last : 0;
	return (batch_layout_valid(job, matrix_last, x_last, y_last, width));
}

static cublasStatus_t
gemv(const struct gemv_request *request, enum cb_gemv_dtype dtype,
    struct cb_gemv_batch batch)
{
	cublasHandle_t handle = request->handle;
	struct cb_gemv_job job = {
		.a = request->a,
		.x = request->x,
		.y = request->y,
		.incx = request->incx,
		.incy = request->incy,
		.dtype = dtype,
		.batch = batch,
		.conjugate = request->op == CUBLAS_OP_C
	};
	const size_t width = scalar_width[dtype];

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!gemv_shape_valid(request->op, request->m, request->n, request->lda,
	    request->incx, request->incy) || !gemv_batch_valid(&batch))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (request->m == 0 || request->n == 0 || batch.count == 0)
		return (CUBLAS_STATUS_SUCCESS);
	if (request->alpha == NULL || request->beta == NULL ||
	    !gemv_layout(&job, request->op, request->m, request->n, request->lda, width))
		return (CUBLAS_STATUS_INVALID_VALUE);
	job.stream = handle->stream;
	if (handle->pointer_mode == CUBLAS_POINTER_MODE_DEVICE) {
		if (handle->backend == &cb_backend_host)
			return (CUBLAS_STATUS_NOT_SUPPORTED);
		job.device_alpha = request->alpha;
		job.device_beta = request->beta;
	} else {
		memcpy(&job.alpha, request->alpha, width);
		memcpy(&job.beta, request->beta, width);
	}
	return (handle->backend->gemv(&job));
}

static bool
host_members_valid(const struct cb_gemv_job *job)
{
	if (job->batch.form != CB_GEMV_POINTERS)
		return (true);
	for (int i = 0; i < job->batch.count; i++) {
		struct cb_gemv_job member = *job;

		cb_gemv_pointer_member(&member, i);
		if (member.a == NULL || member.x == NULL || member.y == NULL)
			return (false);
	}
	return (true);
}

cublasStatus_t
cb_host_gemv(const struct cb_gemv_job *job)
{
	if (!host_members_valid(job))
		return (CUBLAS_STATUS_INVALID_VALUE);
	for (int instance = 0; instance < job->batch.count; instance++) {
		struct cb_gemv_job member = *job;

		cb_gemv_batch_member(&member, instance);
		for (int row = 0; row < member.outputs; row++)
			cb_gemv_cell(&member, row);
	}
	return (CUBLAS_STATUS_SUCCESS);
}

#define GEMV_COMMON_FIELDS(args)                                   \
	.handle = (args)->handle, .op = (args)->trans,             \
	.alpha = (args)->alpha, .beta = (args)->beta,              \
	.m = (args)->m, .n = (args)->n, .lda = (args)->lda,        \
	.incx = (args)->incx, .incy = (args)->incy

#define GEMV_DIRECT_FIELDS(args)                                   \
	GEMV_COMMON_FIELDS(args),                                  \
	.a = (args)->A, .x = (args)->x, .y = (args)->y

#define GEMV_SCALAR_ENTRY(name, type)                                      \
cublasStatus_t                                                             \
cb_impl_ ## name(const struct cb_args_ ## name *args)                      \
{                                                                          \
	const struct gemv_request request = { GEMV_DIRECT_FIELDS(args) };  \
                                                                           \
	return (gemv(&request, type, single));                             \
}

GEMV_SCALAR_ENTRY(cublasSgemv_v2, CB_GEMV_F32)
GEMV_SCALAR_ENTRY(cublasDgemv_v2, CB_GEMV_F64)
GEMV_SCALAR_ENTRY(cublasCgemv_v2, CB_GEMV_C32)
GEMV_SCALAR_ENTRY(cublasZgemv_v2, CB_GEMV_C64)

#undef GEMV_SCALAR_ENTRY

#define GEMV_POINTER_ENTRY(name, type)                                        \
cublasStatus_t                                                                \
cb_impl_ ## name(const struct cb_args_ ## name *args)                         \
{                                                                             \
	const struct gemv_request request = { GEMV_COMMON_FIELDS(args) };     \
	const struct cb_gemv_batch batch = {                                  \
		.a_array = args->Aarray,                                      \
		.x_array = args->xarray,                                      \
		.y_array = args->yarray,                                      \
		.count = args->batchCount,                                    \
		.form = CB_GEMV_POINTERS                                      \
	};                                                                    \
                                                                              \
	return (gemv(&request, type, batch));                                 \
}

GEMV_POINTER_ENTRY(cublasSgemvBatched, CB_GEMV_F32)
GEMV_POINTER_ENTRY(cublasDgemvBatched, CB_GEMV_F64)
GEMV_POINTER_ENTRY(cublasCgemvBatched, CB_GEMV_C32)
GEMV_POINTER_ENTRY(cublasZgemvBatched, CB_GEMV_C64)
#undef GEMV_POINTER_ENTRY

#define GEMV_STRIDED_ENTRY(name, type)                                        \
cublasStatus_t                                                                \
cb_impl_ ## name(const struct cb_args_ ## name *args)                         \
{                                                                             \
	const struct gemv_request request = { GEMV_DIRECT_FIELDS(args) };     \
	const struct cb_gemv_batch batch = {                                  \
		.stride_a = args->strideA,                                    \
		.stride_x = args->stridex,                                    \
		.stride_y = args->stridey,                                    \
		.count = args->batchCount,                                    \
		.form = CB_GEMV_STRIDED                                       \
	};                                                                    \
                                                                              \
	return (gemv(&request, type, batch));                                 \
}

GEMV_STRIDED_ENTRY(cublasSgemvStridedBatched, CB_GEMV_F32)
GEMV_STRIDED_ENTRY(cublasDgemvStridedBatched, CB_GEMV_F64)
GEMV_STRIDED_ENTRY(cublasCgemvStridedBatched, CB_GEMV_C32)
GEMV_STRIDED_ENTRY(cublasZgemvStridedBatched, CB_GEMV_C64)
#undef GEMV_STRIDED_ENTRY

#undef GEMV_DIRECT_FIELDS
#undef GEMV_COMMON_FIELDS
