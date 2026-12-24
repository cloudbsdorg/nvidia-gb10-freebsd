/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "cublas_api_args.h"
#include "cublas_backend.h"
#include "cublas_geam.h"
#include "cublas_internal.h"

#ifdef CB_HAVE_DEVICE
#include "matrix_add_runtime.h"
#endif

struct geam_input {
	const void *data, *scalar;
	cublasOperation_t op;
	int ld;
};

struct geam_request {
	cublasHandle_t handle;
	struct geam_input a, b;
	void *out;
	int rows, cols, ld;
	cudaDataType_t type;
};

static bool
geam_input_shape(const struct geam_request *request, const struct geam_input *input)
{
	if (input->op != CUBLAS_OP_N && input->op != CUBLAS_OP_T &&
	    input->op != CUBLAS_OP_C)
		return (false);
	const int leading_rows = input->op == CUBLAS_OP_N ? request->rows : request->cols;

	return (input->scalar != NULL && input->ld >= 1 && input->ld >= leading_rows &&
	    (input->data == NULL || input->data != request->out ||
	    (input->op == CUBLAS_OP_N && input->ld == request->ld)));
}

static struct cb_matrix_add_view
geam_view(const struct geam_request *request, const struct geam_input *input)
{
	return ((struct cb_matrix_add_view){
	    .data = input->data, .rows = request->rows, .cols = request->cols,
	    .ld = input->ld, .type = request->type, .batches = 1,
	    .flags = cb_matrix_add_op_flags(input->op)
	});
}

static bool
geam_span(const struct cb_matrix_add_view *view, size_t width, uintptr_t *end)
{
	const bool transpose = cb_matrix_add_is_transposed(view);
	const size_t rows = transpose ? view->cols : view->rows;
	const size_t cols = transpose ? view->rows : view->cols;
	const uint64_t elements = (uint64_t)(cols - 1) * view->ld + rows;
	const uintptr_t start = (uintptr_t)view->data;

	if (view->data == NULL || elements > PTRDIFF_MAX / width ||
	    elements > (UINTPTR_MAX - start) / width)
		return (false);
	*end = start + (uintptr_t)elements * width;
	return (true);
}

static bool
geam_input_readable(const struct cb_matrix_add_view *in,
    const struct cb_matrix_add_view *out, uintptr_t out_end, size_t width)
{
	uintptr_t end;

	if (!geam_span(in, width, &end))
		return (false);
	return (in->data == out->data || (uintptr_t)in->data >= out_end ||
	    end <= (uintptr_t)out->data);
}

static cublasStatus_t
geam_scalar(cublasHandle_t handle, struct cb_matrix_add_scalar *value,
    const void *address, cudaDataType_t type, bool readable)
{
	if (handle->pointer_mode == CUBLAS_POINTER_MODE_HOST)
		value->host = cb_vector_value_at(address, type, 0);
#ifdef CB_HAVE_DEVICE
	else if (readable)
		value->device = address;
	else {
		const cublasStatus_t status = cb_matrix_read_device_scalar(address,
		    type, handle->stream, &value->host);

		if (status != CUBLAS_STATUS_SUCCESS)
			return (status);
	}
#endif
	return (readable || cb_matrix_add_scalar_zero(value->host) ?
	    CUBLAS_STATUS_SUCCESS : CUBLAS_STATUS_INVALID_VALUE);
}

static cublasStatus_t
geam_dispatch(cublasHandle_t handle, const struct cb_matrix_add_job *job)
{
	if (handle->backend == &cb_backend_host) {
		for (size_t col = 0; col < job->c.cols; col++)
			for (size_t row = 0; row < job->c.rows; row++)
				cb_matrix_add_cell(job, row, col, 0);
		return (CUBLAS_STATUS_SUCCESS);
	}
#ifdef CB_HAVE_DEVICE
	return (cb_device_geam(job, handle->stream));
#else
	return (CUBLAS_STATUS_NOT_SUPPORTED);
#endif
}

static bool
geam_backend_available(cublasHandle_t handle)
{
	if (handle->backend == &cb_backend_host)
		return (handle->pointer_mode == CUBLAS_POINTER_MODE_HOST);
#ifdef CB_HAVE_DEVICE
	return (true);
#else
	return (false);
#endif
}

static cublasStatus_t
geam(const struct geam_request *request)
{
	cublasHandle_t handle = request->handle;
	const size_t width = cb_vector_width(request->type);
	struct cb_matrix_add_job job = {
		.a = geam_view(request, &request->a),
		.b = geam_view(request, &request->b),
		.c = geam_view(request, &(struct geam_input){
		    .data = request->out, .op = CUBLAS_OP_N, .ld = request->ld }),
		.output = request->out, .scale_type = request->type
	};
	uintptr_t out_end;
	cublasStatus_t status;

	if (!cb_handle_valid(handle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (request->rows < 0 || request->cols < 0 || request->ld < 1 ||
	    request->ld < request->rows || !geam_input_shape(request, &request->a) ||
	    !geam_input_shape(request, &request->b))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (request->rows == 0 || request->cols == 0)
		return (CUBLAS_STATUS_SUCCESS);
	if (!geam_span(&job.c, width, &out_end))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (!geam_backend_available(handle))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	status = geam_scalar(handle, &job.alpha, request->a.scalar, request->type,
	    geam_input_readable(&job.a, &job.c, out_end, width));
	if (status == CUBLAS_STATUS_SUCCESS)
		status = geam_scalar(handle, &job.beta, request->b.scalar, request->type,
		    geam_input_readable(&job.b, &job.c, out_end, width));
	return (status == CUBLAS_STATUS_SUCCESS ? geam_dispatch(handle, &job) : status);
}

#define GEAM_ENTRY(name, datatype)                                         \
cublasStatus_t                                                             \
cb_impl_ ## name(const struct cb_args_ ## name *a)                          \
{                                                                          \
	const struct geam_request request = {                              \
		.handle = a->handle, .rows = a->m, .cols = a->n, .ld = a->ldc, \
		.a = { a->A, a->alpha, a->transa, a->lda },                  \
		.b = { a->B, a->beta, a->transb, a->ldb },                   \
		.out = a->C, .type = datatype                              \
	};                                                                 \
	return (geam(&request));                                           \
}

GEAM_ENTRY(cublasSgeam, CUDA_R_32F)
GEAM_ENTRY(cublasDgeam, CUDA_R_64F)
GEAM_ENTRY(cublasCgeam, CUDA_C_32F)
GEAM_ENTRY(cublasZgeam, CUDA_C_64F)
