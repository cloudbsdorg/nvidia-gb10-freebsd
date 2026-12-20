/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_LU_SCALAR_MATH_H_
#define CB_LU_SCALAR_MATH_H_

#include <stdbool.h>
#include <stddef.h>

#include "../cuda-native/sdk/include/cuComplex.h"
#include "complex_f64_math.h"

#ifdef __CUDACC__
#define CB_LU_HD __host__ __device__
#else
#define CB_LU_HD
#endif

enum cb_lu_type {
	CB_LU_FLOAT, CB_LU_DOUBLE, CB_LU_COMPLEX, CB_LU_COMPLEX_DOUBLE
};

static inline CB_LU_HD size_t
cb_lu_index(int row, int col, int ld)
{
	return ((size_t)row + (size_t)col * ld);
}

static inline size_t
cb_lu_type_size(enum cb_lu_type type)
{
	if (type == CB_LU_FLOAT)
		return (sizeof(float));
	if (type == CB_LU_DOUBLE)
		return (sizeof(double));
	return (type == CB_LU_COMPLEX_DOUBLE ? sizeof(cuDoubleComplex) :
	    sizeof(cuComplex));
}

static inline CB_LU_HD bool
cb_lu_complex_zero(cuComplex value)
{
	return (value.x == 0 && value.y == 0);
}

/* Float components and their products fit in the normal double range,
 * including squares of the smallest float subnormals.
 */
static inline CB_LU_HD cuComplex
cb_lu_complex_divide(cuComplex numerator, cuComplex denominator)
{
	const double nr = numerator.x, ni = numerator.y;
	const double dr = denominator.x, di = denominator.y;
	const double squared = dr * dr + di * di;

	return (make_cuComplex((float)((nr * dr + ni * di) / squared),
	    (float)((ni * dr - nr * di) / squared)));
}

static inline CB_LU_HD cuComplex
cb_lu_complex_sub_product(cuComplex value, cuComplex lhs, cuComplex rhs)
{
	const double product_real = (double)lhs.x * rhs.x - (double)lhs.y * rhs.y;
	const double product_imag = (double)lhs.x * rhs.y + (double)lhs.y * rhs.x;

	return (make_cuComplex((float)(value.x - product_real),
	    (float)(value.y - product_imag)));
}

static inline CB_LU_HD bool
cb_lu_complex_f64_zero(cuDoubleComplex value)
{
	return (value.x == 0 && value.y == 0);
}

static inline CB_LU_HD cuDoubleComplex
cb_lu_complex_f64_sub_product(cuDoubleComplex value, cuDoubleComplex lhs,
    cuDoubleComplex rhs)
{
	const double product_real = lhs.x * rhs.x - lhs.y * rhs.y;
	const double product_imag = lhs.x * rhs.y + lhs.y * rhs.x;

	const cuDoubleComplex out = {
		value.x - product_real, value.y - product_imag
	};

	return (out);
}

#endif
