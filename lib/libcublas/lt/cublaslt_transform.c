/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <string.h>

#include "cublas_api_args.h"
#include "cublaslt_internal.h"
#include "cublaslt_transform.h"

#ifdef CB_HAVE_DEVICE
#include "../matrix_add_runtime.h"
#endif

struct transform_settings {
	int32_t scale, pointer_mode, trans_a, trans_b;
};

static int32_t
transform_descriptor_value(cublasLtMatrixTransformDesc_t desc,
    cublasLtMatrixTransformDescAttributes_t attribute)
{
	int32_t value;

	memcpy(&value, desc->attr[attribute], sizeof(value));
	return (value);
}

static struct transform_settings
transform_settings_read(cublasLtMatrixTransformDesc_t desc)
{
	return ((struct transform_settings){
	    .scale = transform_descriptor_value(desc,
		CUBLASLT_MATRIX_TRANSFORM_DESC_SCALE_TYPE),
	    .pointer_mode = transform_descriptor_value(desc,
		CUBLASLT_MATRIX_TRANSFORM_DESC_POINTER_MODE),
	    .trans_a = transform_descriptor_value(desc,
		CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSA),
	    .trans_b = transform_descriptor_value(desc,
		CUBLASLT_MATRIX_TRANSFORM_DESC_TRANSB)
	});
}

static bool
transform_op_valid(int32_t op)
{
	return (op == CUBLAS_OP_N || op == CUBLAS_OP_T || op == CUBLAS_OP_C);
}

static cublasStatus_t
transform_settings_check(const struct transform_settings *settings,
    enum cblt_backend backend)
{
	if (!transform_op_valid(settings->trans_a) ||
	    !transform_op_valid(settings->trans_b))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (!cb_vector_exec_valid(settings->scale) || backend == CBLT_UNAVAILABLE)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	if (settings->pointer_mode != CUBLASLT_POINTER_MODE_HOST &&
	    (settings->pointer_mode != CUBLASLT_POINTER_MODE_DEVICE ||
	    backend != CBLT_DEVICE))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	return (CUBLAS_STATUS_SUCCESS);
}

static struct cb_matrix_add_view
transform_view(const struct cblt_matrix_info *matrix, const void *data,
    cublasOperation_t op)
{
	const unsigned int flags = cb_matrix_add_op_flags(op);
	const bool transpose = cb_matrix_add_flags_transposed(flags);

	return ((struct cb_matrix_add_view){
	    .data = data,
	    .rows = transpose ? matrix->cols : matrix->rows,
	    .cols = transpose ? matrix->rows : matrix->cols,
	    .ld = matrix->ld, .stride = matrix->stride, .batches = matrix->batch,
	    .type = matrix->type,
	    .flags = flags | (matrix->order == CUBLASLT_ORDER_ROW ?
		CB_MATRIX_ADD_ROW_MAJOR : 0)
	});
}

static bool
transform_batch_span(const struct cb_matrix_add_view *view, size_t elements,
    size_t limit, bool output, size_t *span)
{
	const size_t preceding_batches = view->batches - 1;

	if (preceding_batches != 0 &&
	    ((output && view->stride < elements) ||
	    view->stride > (limit - elements) / preceding_batches))
		return (false);
	*span = elements + preceding_batches * view->stride;
	return (true);
}

/* Bound the last copied element including matrix and batch padding. */
static bool
transform_extent_valid(const struct cb_matrix_add_view *view, size_t width,
    bool output)
{
	const bool rows_are_major = cb_matrix_add_is_row_major(view) !=
	    cb_matrix_add_is_transposed(view);
	const size_t major = rows_are_major ? view->rows : view->cols;
	const size_t minor = rows_are_major ? view->cols : view->rows;
	const size_t limit = PTRDIFF_MAX / width;
	size_t span;

	if (view->ld < minor)
		return (false);
	if (major == 0 || minor == 0)
		return (true);
	if (minor > limit || major - 1 > (limit - minor) / view->ld)
		return (false);

	const size_t elements = (major - 1) * view->ld + minor;

	return (transform_batch_span(view, elements, limit, output, &span) &&
	    (uintptr_t)view->data <= UINTPTR_MAX - (span * width - 1));
}

static cublasStatus_t
transform_layout_check(struct cb_matrix_add_view *view,
    cublasLtMatrixLayout_t layout, const void *data, cublasOperation_t op,
    cudaDataType_t scale, bool output)
{
	if (!cblt_object_live(layout, CBLT_LAYOUT_MAGIC))
		return (CUBLAS_STATUS_INVALID_VALUE);
	const struct cblt_matrix_info *matrix = &layout->info;
	const size_t width = cb_vector_width(matrix->type);

	if (matrix->batch <= 0 || matrix->ld < 0)
		return (CUBLAS_STATUS_INVALID_VALUE);
	if ((matrix->order != CUBLASLT_ORDER_COL &&
	    matrix->order != CUBLASLT_ORDER_ROW) || matrix->plane != 0 ||
	    matrix->stride < 0 || width == 0 ||
	    cb_vector_complex(matrix->type) != cb_vector_complex(scale))
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	*view = transform_view(matrix, data, op);
	return (transform_extent_valid(view, width, output) ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_INVALID_VALUE);
}

static bool
transform_input_fits(const struct cb_matrix_add_view *input,
    const struct cb_matrix_add_view *output)
{
	if (input->rows != output->rows || input->cols != output->cols ||
	    input->batches != output->batches)
		return (false);
	/* Aliasing the output is safe only for an elementwise identical view. */
	return (input->data != output->data ||
	    (!cb_matrix_add_is_transposed(input) &&
	    input->type == output->type &&
	    cb_matrix_add_is_row_major(input) ==
	    cb_matrix_add_is_row_major(output) && input->ld == output->ld &&
	    input->stride == output->stride));
}

static cublasStatus_t
transform_scalar_prepare(struct cb_matrix_add_scalar *scalar,
    const void *address, cublasLtPointerMode_t mode, cudaDataType_t scale,
    cudaStream_t stream, bool omitted)
{
	if (mode == CUBLASLT_POINTER_MODE_HOST)
		scalar->host = cb_vector_value_at(address, scale, 0);
	else if (!omitted)
		scalar->device = address;
#ifdef CB_HAVE_DEVICE
	else {
		const cublasStatus_t status = cb_matrix_read_device_scalar(
		    address, scale, stream, &scalar->host);

		if (status != CUBLAS_STATUS_SUCCESS)
			return (status);
	}
#else
	(void)stream;
#endif
	return (!omitted || cb_matrix_add_scalar_zero(scalar->host) ?
	    CUBLAS_STATUS_SUCCESS : CUBLAS_STATUS_INVALID_VALUE);
}

struct transform_operand {
	const void *data, *scale_address;
	cublasLtMatrixLayout_t layout;
	cublasOperation_t op;
};

static cublasStatus_t
transform_input_prepare(struct cb_matrix_add_view *view,
    struct cb_matrix_add_scalar *scalar, const struct transform_operand *input,
    const struct cb_matrix_add_job *job, cublasLtPointerMode_t mode,
    cudaStream_t stream)
{
	if (input->data != NULL) {
		const cublasStatus_t status = transform_layout_check(view,
		    input->layout, input->data, input->op, job->scale_type, false);

		if (status != CUBLAS_STATUS_SUCCESS)
			return (status);
		if (!transform_input_fits(view, &job->c))
			return (CUBLAS_STATUS_INVALID_VALUE);
	} else if (input->layout != NULL &&
	    !cblt_object_live(input->layout, CBLT_LAYOUT_MAGIC))
		return (CUBLAS_STATUS_INVALID_VALUE);
	return (transform_scalar_prepare(scalar, input->scale_address, mode,
	    job->scale_type, stream, input->data == NULL));
}

static cublasStatus_t
transform_dispatch(const struct cb_matrix_add_job *job,
    enum cblt_backend backend, cudaStream_t stream)
{
	if (job->c.rows == 0 || job->c.cols == 0)
		return (CUBLAS_STATUS_SUCCESS);
#ifdef CB_HAVE_DEVICE
	if (backend == CBLT_DEVICE)
		return (cblt_transform_device(job, stream));
#else
	(void)backend;
	(void)stream;
#endif
	for (size_t batch = 0; batch < (size_t)job->c.batches; batch++)
		for (size_t col = 0; col < job->c.cols; col++)
			for (size_t row = 0; row < job->c.rows; row++)
				cb_matrix_add_cell(job, row, col, batch);
	return (CUBLAS_STATUS_SUCCESS);
}

cublasStatus_t
cb_impl_cublasLtMatrixTransform(
    const struct cb_args_cublasLtMatrixTransform *args)
{
	if (!cblt_handle_valid(args->lightHandle))
		return (CUBLAS_STATUS_NOT_INITIALIZED);
	if (!cblt_object_live(args->transformDesc, CBLT_TRANSFORM_MAGIC) ||
	    args->alpha == NULL || args->beta == NULL || args->C == NULL)
		return (CUBLAS_STATUS_INVALID_VALUE);

	const struct transform_settings settings =
	    transform_settings_read(args->transformDesc);
	const enum cblt_backend backend = cblt_backend_select();
	cublasStatus_t status = transform_settings_check(&settings, backend);
	struct cb_matrix_add_job job = {
	    .output = args->C, .scale_type = settings.scale
	};

	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	status = transform_layout_check(&job.c, args->Cdesc, args->C, CUBLAS_OP_N,
	    job.scale_type, true);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);

	const struct transform_operand left = {
	    .data = args->A, .scale_address = args->alpha, .layout = args->Adesc,
	    .op = settings.trans_a
	};
	const struct transform_operand right = {
	    .data = args->B, .scale_address = args->beta, .layout = args->Bdesc,
	    .op = settings.trans_b
	};

	status = transform_input_prepare(&job.a, &job.alpha, &left, &job,
	    settings.pointer_mode, args->stream);
	if (status == CUBLAS_STATUS_SUCCESS)
		status = transform_input_prepare(&job.b, &job.beta, &right, &job,
		    settings.pointer_mode, args->stream);
	if (status != CUBLAS_STATUS_SUCCESS)
		return (status);
	return (transform_dispatch(&job, backend, args->stream));
}
