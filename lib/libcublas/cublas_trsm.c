/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <stdint.h>

#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_internal.h"
#include "matrix_memory_region.h"
#include "trmv_math.h"

static const size_t scalar_width[] = {
	[CB_TRSM_F32] = sizeof(float),
	[CB_TRSM_F64] = sizeof(double),
	[CB_TRSM_C32] = sizeof(cuComplex),
	[CB_TRSM_C64] = sizeof(cuDoubleComplex)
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
triangle_modes_valid(cublasFillMode_t uplo, cublasOperation_t op,
    cublasDiagType_t diag)
{
	return ((uplo == CUBLAS_FILL_MODE_LOWER || uplo == CUBLAS_FILL_MODE_UPPER) &&
	    (op == CUBLAS_OP_N || op == CUBLAS_OP_T || op == CUBLAS_OP_C) &&
	    (diag == CUBLAS_DIAG_NON_UNIT || diag == CUBLAS_DIAG_UNIT));
}

static cublasStatus_t
trsm_host(const struct cb_trsm_job *job, bool zero)
{
	struct cb_trsm_factor factor;
	struct cb_trsm_members members = {
		.a_ptr = job->a,
		.b_ptr = job->b,
		.a_array = job->batch.a_array,
		.b_array = job->batch.b_array
	};

	if (job->device_alpha != NULL)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	trsm_alpha_host(job, NULL, &factor);
	/* The host oracle can reject a missing member before any writes.
	 * Device tables are consumed on the stream. */
	for (int member = 0; member < job->batch.count; member++)
		if (trsm_member_b(job, member, members.b_ptr,
		    members.b_array) == NULL ||
		    (!zero && trsm_member_a(job, member, members.a_ptr,
		    members.a_array) == NULL))
			return (CUBLAS_STATUS_INVALID_VALUE);
	for (int member = 0; member < job->batch.count; member++)
		for (int rhs = 0; rhs < job->rhs_count; rhs++)
			cb_trsm_rhs_member(job, rhs, member, factor, members);
	return (CUBLAS_STATUS_SUCCESS);
}

static bool
load_host_alpha(struct cb_trsm_job *job, const void *alpha)
{
	switch (job->type) {
	case CB_TRSM_F32:
		job->alpha.real = *(const float *)alpha;
		return (job->alpha.real == 0.0);
	case CB_TRSM_F64:
		job->alpha.real = *(const double *)alpha;
		return (job->alpha.real == 0.0);
	case CB_TRSM_C32:
		job->alpha.complex_f32 = *(const cuComplex *)alpha;
		return (cb_c32_zero(job->alpha.complex_f32));
	case CB_TRSM_C64:
		job->alpha.complex_f64 = *(const cuDoubleComplex *)alpha;
		return (trsm_c64_zero(job->alpha.complex_f64));
	}
	return (false);
}

static cublasStatus_t
trsm_dispatch(cublasHandle_t handle, struct cb_trsm_job *job, bool zero)
{
	job->stream = handle->stream;
	if (handle->backend == &cb_backend_host)
		return (trsm_host(job, zero));
#ifdef CB_HAVE_DEVICE
	return (cb_device_trsm(job));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

static cublasStatus_t
trsm_execute(cublasHandle_t handle, struct cb_trsm_job *job, const void *alpha,
    size_t width)
{
	const bool a_fits = extent_fits(job->order, job->order, job->lda, width);
	bool zero = false;

	if (handle->pointer_mode == CUBLAS_POINTER_MODE_DEVICE) {
		/* The stream decides whether alpha is zero. Keep alpha and any
		 * unused A address untouched on the host. */
		if (!a_fits)
			return (CUBLAS_STATUS_INVALID_VALUE);
		job->device_alpha = alpha;
	} else {
		zero = load_host_alpha(job, alpha);
		if (!zero && (!a_fits || (job->batch.pointer_arrays ?
		    job->batch.a_array == NULL : job->a == NULL)))
			return (CUBLAS_STATUS_INVALID_VALUE);
	}
	return (trsm_dispatch(handle, job, zero));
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
	if ((!left && request->side != CUBLAS_SIDE_RIGHT) ||
	    !triangle_modes_valid(request->uplo, request->op, request->diag) ||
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
TRSM_SCALAR_ENTRY(cublasZtrsm_v2, CB_TRSM_C64)

#undef TRSM_SCALAR_ENTRY

#define TRSM_BATCH_ENTRY(name, type)                                          \
cublasStatus_t                                                                \
cb_impl_ ## name(const struct cb_args_ ## name *args)                         \
{                                                                             \
	const struct trsm_request request = { TRSM_COMMON_FIELDS(args) };     \
	const struct cb_trsm_batch batch = {                                  \
		.a_array = args->Aarray,                                      \
		.b_array = args->Barray,                                      \
		.count = args->batchCount,                                    \
		.pointer_arrays = true                                        \
	};                                                                    \
                                                                              \
	return (trsm(&request, type, batch));                                 \
}

TRSM_BATCH_ENTRY(cublasDtrsmBatched, CB_TRSM_F64)
TRSM_BATCH_ENTRY(cublasCtrsmBatched, CB_TRSM_C32)
TRSM_BATCH_ENTRY(cublasZtrsmBatched, CB_TRSM_C64)

#undef TRSM_BATCH_ENTRY

#undef TRSM_DIRECT_FIELDS
#undef TRSM_COMMON_FIELDS

enum triangular_vector_operation {
	TRIANGULAR_VECTOR_SOLVE,
	TRIANGULAR_VECTOR_MULTIPLY
};

/* CUBLAS_OP_T and CUBLAS_OP_C change how the kernel uses the coefficients.
 * The stored triangle is still the one named by uplo.
 */
static bool
trmv_overlaps_read_triangle(const struct cb_memory_region *matrix,
    const struct cb_memory_region *vector, cublasFillMode_t uplo,
    cublasDiagType_t diag)
{
	if (!cb_memory_regions_overlap(matrix, vector))
		return (false);

	const bool lower = uplo == CUBLAS_FILL_MODE_LOWER;
	const bool unit = diag == CUBLAS_DIAG_UNIT;

	for (uint64_t col = 0; col < matrix->count; col++) {
		const uint64_t first_row = lower ? col + unit : 0;
		const uint64_t end_row = lower ? matrix->count : col + !unit;

		if (first_row == end_row)
			continue;
		const uint64_t offset = col * matrix->step + first_row * vector->width;
		const uint64_t width = (end_row - first_row) * vector->width;
		const struct cb_memory_region coefficients = {
			.first = matrix->first + offset, .width = width,
			.step = width, .count = 1
		};

		if (cb_memory_regions_overlap(&coefficients, vector))
			return (true);
	}
	return (false);
}

static bool
triangular_vector_buffers_fit(const struct cb_trsm_job *job, cublasFillMode_t uplo,
    cublasDiagType_t diag, enum triangular_vector_operation operation)
{
	const uint64_t width = scalar_width[job->type];
	const int64_t inc = job->vector_stride;
	const uint64_t stride = inc < 0 ? -inc : inc;
	const struct cb_memory_region matrix = {
		.first = (uintptr_t)job->a, .width = (uint64_t)job->order * width,
		.step = (uint64_t)job->lda * width, .count = (uint64_t)job->order
	};
	const struct cb_memory_region vector = {
		.first = (uintptr_t)job->b, .width = width,
		.step = stride * width, .count = (uint64_t)job->order
	};

	if (!cb_memory_region_fits(&matrix) || !cb_memory_region_fits(&vector))
		return (false);
	return (operation != TRIANGULAR_VECTOR_MULTIPLY ||
	    !trmv_overlaps_read_triangle(&matrix, &vector, uplo, diag));
}

static cublasStatus_t
trmv_dispatch(cublasHandle_t handle, struct cb_trsm_job *job)
{
	if (handle->backend == &cb_backend_host) {
		cb_trmv_vector(job);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	job->stream = handle->stream;
	return (cb_device_trmv(job));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

static cublasStatus_t
triangular_vector(cublasHandle_t handle, cublasFillMode_t uplo,
    cublasOperation_t op, cublasDiagType_t diag, struct cb_trsm_job *job,
    enum triangular_vector_operation operation)
{
	const int minimum_ld = job->order > 0 ? job->order : 1;

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!triangle_modes_valid(uplo, op, diag) || job->order < 0 ||
	    job->lda < minimum_ld || job->vector_stride == 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (job->order == 0)
		return (CUBLAS_STATUS_SUCCESS);
	if (!triangular_vector_buffers_fit(job, uplo, diag, operation))
		return (CUBLAS_STATUS_INVALID_VALUE);

	job->a_transposed = op != CUBLAS_OP_N;
	job->conjugate = op == CUBLAS_OP_C;
	job->forward = (uplo == CUBLAS_FILL_MODE_LOWER) != job->a_transposed;
	job->unit = diag == CUBLAS_DIAG_UNIT;
	if (operation == TRIANGULAR_VECTOR_MULTIPLY)
		return (trmv_dispatch(handle, job));
	return (trsm_dispatch(handle, job, false));
}

#define TRIANGULAR_VECTOR_ENTRY(name, dtype, operation)                       \
cublasStatus_t                                                                \
cb_impl_ ## name(const struct cb_args_ ## name *args)                         \
{                                                                             \
	struct cb_trsm_job job = {                                            \
		.a = args->A, .b = args->x, .order = args->n, .lda = args->lda, \
		.vector_stride = args->incx, .rhs_count = 1, .type = dtype,   \
		.unscaled_rhs = true, .batch = single                         \
	};                                                                    \
                                                                              \
	return (triangular_vector(args->handle, args->uplo, args->trans,       \
	    args->diag, &job, operation));                                     \
}

TRIANGULAR_VECTOR_ENTRY(cublasStrsv_v2, CB_TRSM_F32, TRIANGULAR_VECTOR_SOLVE)
TRIANGULAR_VECTOR_ENTRY(cublasDtrsv_v2, CB_TRSM_F64, TRIANGULAR_VECTOR_SOLVE)
TRIANGULAR_VECTOR_ENTRY(cublasCtrsv_v2, CB_TRSM_C32, TRIANGULAR_VECTOR_SOLVE)
TRIANGULAR_VECTOR_ENTRY(cublasZtrsv_v2, CB_TRSM_C64, TRIANGULAR_VECTOR_SOLVE)
TRIANGULAR_VECTOR_ENTRY(cublasStrmv_v2, CB_TRSM_F32, TRIANGULAR_VECTOR_MULTIPLY)
TRIANGULAR_VECTOR_ENTRY(cublasDtrmv_v2, CB_TRSM_F64, TRIANGULAR_VECTOR_MULTIPLY)
TRIANGULAR_VECTOR_ENTRY(cublasCtrmv_v2, CB_TRSM_C32, TRIANGULAR_VECTOR_MULTIPLY)
TRIANGULAR_VECTOR_ENTRY(cublasZtrmv_v2, CB_TRSM_C64, TRIANGULAR_VECTOR_MULTIPLY)
#undef TRIANGULAR_VECTOR_ENTRY
