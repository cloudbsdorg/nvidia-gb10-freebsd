/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_SOLVER_SPAN_H_
#define CUBLAS_SOLVER_SPAN_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Check the last element of a column-major span after validating the shape. */
static inline bool
cb_solver_extent_fits(int rows, int cols, int ld, size_t width)
{
	const int64_t last = (int64_t)(cols - 1) * ld + rows - 1;

	return (last < PTRDIFF_MAX / (int64_t)width);
}

#endif /* CUBLAS_SOLVER_SPAN_H_ */
