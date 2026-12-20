/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_LU_INVERSE_MATH_H_
#define CUBLAS_LU_INVERSE_MATH_H_

#include "lu_solve_math.h"
#include "vector_value.h"

struct cb_lu_inverse {
	int order, lda, ldc;
	cudaDataType_t storage;
	enum cb_trsm_type solve_type;
};

enum { CB_INVERSE_SUCCESS = 0 };

/* Copy the object-pointer representation from its declared table type. */
static inline CB_HD void *
cb_inverse_batch_address(const void *table, size_t member)
{
	void *address;

	__builtin_memcpy(&address, (const unsigned char *)table +
	    member * sizeof(address), sizeof(address));
	return (address);
}

static inline CB_HD int
cb_lu_singular_diagonal(const struct cb_lu_inverse *shape, const void *factor)
{
	const int64_t step = (int64_t)shape->lda + 1;

	for (int col = 0; col < shape->order; col++) {
		const struct cb_vector_value diagonal = cb_vector_value_at(factor,
		    shape->storage, col * step);

		if (diagonal.re == 0 && diagonal.im == 0)
			return (col + 1);
	}
	return (CB_INVERSE_SUCCESS);
}

static inline CB_HD void
cb_inverse_seed_column(unsigned char *column, cudaDataType_t storage,
    int order, int diagonal)
{
	for (int row = 0; row < order; row++) {
		const struct cb_vector_value identity = {
			row == diagonal ? 1.0 : 0.0, 0.0
		};

		cb_vector_store_at(column, storage, row, identity);
	}
}

/* Solve A*C=I directly in the caller's output. A zero U diagonal stops the
 * entire member before changing any output element. */
static inline CB_HD int
cb_lu_invert_from_factors(const struct cb_lu_inverse *shape,
    const void *factor, const int *pivots, void *output)
{
	const int singular = cb_lu_singular_diagonal(shape, factor);

	if (singular != CB_INVERSE_SUCCESS)
		return (singular);

#ifdef __cplusplus
	struct cb_lu_solve solve = {};
#else
	struct cb_lu_solve solve = {0};
#endif
	solve.order = shape->order;
	solve.lda = shape->lda;
	solve.type = shape->solve_type;
	solve.width = cb_vector_width(shape->storage);
	solve.operation = CUBLAS_OP_N;
	for (int col = 0; col < shape->order; col++) {
		unsigned char *rhs = (unsigned char *)output +
		    (size_t)col * shape->ldc * solve.width;

		cb_inverse_seed_column(rhs, shape->storage, shape->order, col);
		cb_lu_solve_column(&solve, factor, pivots, rhs);
	}
	return (CB_INVERSE_SUCCESS);
}

#endif /* CUBLAS_LU_INVERSE_MATH_H_ */
