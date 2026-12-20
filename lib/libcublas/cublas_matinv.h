/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_MATINV_H_
#define CB_MATINV_H_

#include "lu_factor_math.h"
#include "lu_inverse_math.h"

enum {
	CB_MATINV_MAX_ORDER = 32,  /* The public MATINV order limit. */
	CB_MATINV_FACTOR_CELLS = CB_MATINV_MAX_ORDER * CB_MATINV_MAX_ORDER
};

struct cb_matinv_job {
	const void *input, *output;
	int *info;
	int batch, input_ld;
	struct cb_lu_inverse shape;
	enum cb_lu_type factor_type;
};

/* Copy only the n-by-n active part into a compact factor buffer. */
static inline CB_HD void
cb_matinv_copy(const struct cb_matinv_job *job, const void *input, void *factor)
{
	const int n = job->shape.order;
	const cudaDataType_t storage = job->shape.storage;

	for (int col = 0; col < n; col++)
		for (int row = 0; row < n; row++)
			cb_vector_store_at(factor, storage, cb_lu_index(row, col, n),
			    cb_vector_value_at(input, storage,
			    cb_lu_index(row, col, job->input_ld)));
}

static inline CB_HD void
cb_matinv_member(const struct cb_matinv_job *job, size_t member, void *factor,
    int *pivots)
{
	const int n = job->shape.order;

	if (n == 0) {
		job->info[member] = CB_INVERSE_SUCCESS;
		return;
	}

	const void *input = cb_inverse_batch_address(job->input, member);
	void *output = cb_inverse_batch_address(job->output, member);

	if (input == NULL || output == NULL)
		return;
	cb_matinv_copy(job, input, factor);
	const int singular = cb_lu_factor_matrix(job->factor_type, factor, n, n,
	    pivots);

	job->info[member] = singular == CB_INVERSE_SUCCESS ?
	    cb_lu_invert_from_factors(&job->shape, factor, pivots, output) : singular;
}

#ifdef __cplusplus
extern "C" {
#endif
cublasStatus_t cb_matinv_device(const struct cb_matinv_job *, cudaStream_t);
#ifdef __cplusplus
}
#endif

#endif /* CB_MATINV_H_ */
