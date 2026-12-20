/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_MATRIX_ADD_MATH_H_
#define CB_MATRIX_ADD_MATH_H_

#include "vector_value.h"

struct cb_matrix_add_view {
	const void *data;
	size_t rows, cols, ld, stride;
	int32_t batches;
	cudaDataType_t type;
	bool row_major, transpose, conjugate;
};

struct cb_matrix_add_scalar {
	const void *device;
	struct cb_vector_value host;
};

struct cb_matrix_add_job {
	struct cb_matrix_add_view a, b, c;
	struct cb_matrix_add_scalar alpha, beta;
	void *output;
	cudaDataType_t scale_type;
};

static inline CB_HD bool
cb_matrix_add_scalar_zero(struct cb_vector_value value)
{
	return (value.re == 0.0 && value.im == 0.0);
}

static inline CB_HD size_t
cb_matrix_add_index(const struct cb_matrix_add_view *view,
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
cb_matrix_add_scaled(const struct cb_matrix_add_view *view,
    const struct cb_matrix_add_scalar *scalar, cudaDataType_t scale_type,
    size_t row, size_t col, size_t batch)
{
	struct cb_vector_value value = { 0.0, 0.0 };

	if (view->data == NULL)
		return (value);
	struct cb_vector_value factor = scalar->host;

	if (scalar->device != NULL)
		factor = cb_vector_value_at(scalar->device, scale_type, 0);
	if (!cb_matrix_add_scalar_zero(factor)) {
		value = cb_vector_value_at(view->data, view->type,
		    cb_matrix_add_index(view, row, col, batch));
		if (view->conjugate)
			value.im = -value.im;
		value = cb_vector_product(factor, value, scale_type);
	}
	return (value);
}

static inline CB_HD void
cb_matrix_add_cell(const struct cb_matrix_add_job *job,
    size_t row, size_t col, size_t batch)
{
	const struct cb_vector_value a = cb_matrix_add_scaled(&job->a,
	    &job->alpha, job->scale_type, row, col, batch);
	const struct cb_vector_value b = cb_matrix_add_scaled(&job->b,
	    &job->beta, job->scale_type, row, col, batch);
	struct cb_vector_value result;

	if (cb_vector_wide(job->scale_type))
		result = (struct cb_vector_value){ a.re + b.re, a.im + b.im };
	else
		result = (struct cb_vector_value){
		    (float)a.re + (float)b.re, (float)a.im + (float)b.im
		};
	cb_vector_store_at(job->output, job->c.type,
	    cb_matrix_add_index(&job->c, row, col, batch), result);
}

#endif /* CB_MATRIX_ADD_MATH_H_ */
