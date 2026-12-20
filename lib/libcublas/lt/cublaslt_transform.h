/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLASLT_TRANSFORM_H_
#define CUBLASLT_TRANSFORM_H_

#include "../vector_value.h"

struct cblt_transform_view {
	const void *data;
	size_t rows, cols, ld, stride;
	int32_t batches;
	cudaDataType_t type;
	bool row_major, transpose, conjugate;
};

struct cblt_transform_scalar {
	const void *device;
	struct cb_vector_value host;
};

struct cblt_transform_job {
	struct cblt_transform_view a, b, c;
	struct cblt_transform_scalar alpha, beta;
	void *output;
	cudaDataType_t scale_type;
};

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cblt_transform_device(const struct cblt_transform_job *,
    cudaStream_t);
cublasStatus_t cblt_transform_read_device_scalar(const void *, cudaDataType_t,
    cudaStream_t, struct cb_vector_value *);
#ifdef __cplusplus
}
#endif

static inline CB_HD bool
cblt_transform_scalar_zero(struct cb_vector_value value)
{
	return (value.re == 0.0 && value.im == 0.0);
}

static inline CB_HD size_t
cblt_transform_index(const struct cblt_transform_view *view,
    size_t row, size_t col, size_t batch)
{
	if (view->transpose) {
		const size_t swap = row;

		row = col;
		col = swap;
	}
	return (batch * view->stride +
	    (view->row_major ? row * view->ld + col : col * view->ld + row));
}

static inline CB_HD struct cb_vector_value
cblt_transform_scaled(const struct cblt_transform_view *view,
    const struct cblt_transform_scalar *scalar, cudaDataType_t scale_type,
    size_t row, size_t col, size_t batch)
{
	struct cb_vector_value value = { 0.0, 0.0 };

	if (view->data == NULL)
		return (value);
	struct cb_vector_value factor = scalar->host;

	if (scalar->device != NULL)
		factor = cb_vector_value_at(scalar->device, scale_type, 0);
	if (!cblt_transform_scalar_zero(factor)) {
		value = cb_vector_value_at(view->data, view->type,
		    cblt_transform_index(view, row, col, batch));
		if (view->conjugate)
			value.im = -value.im;
		value = cb_vector_product(factor, value, scale_type);
	}
	return (value);
}

static inline CB_HD void
cblt_transform_cell(const struct cblt_transform_job *job,
    size_t row, size_t col, size_t batch)
{
	const struct cb_vector_value a = cblt_transform_scaled(&job->a,
	    &job->alpha, job->scale_type, row, col, batch);
	const struct cb_vector_value b = cblt_transform_scaled(&job->b,
	    &job->beta, job->scale_type, row, col, batch);
	struct cb_vector_value result;

	if (cb_vector_wide(job->scale_type))
		result = (struct cb_vector_value){ a.re + b.re, a.im + b.im };
	else
		result = (struct cb_vector_value){
		    (float)a.re + (float)b.re, (float)a.im + (float)b.im
		};
	cb_vector_store_at(job->output, job->c.type,
	    cblt_transform_index(&job->c, row, col, batch), result);
}

#endif /* CUBLASLT_TRANSFORM_H_ */
