/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_SOLVER_NUMERIC_FIXTURE_H
#define CUBLAS_SOLVER_NUMERIC_FIXTURE_H

#include <array>
#include <cassert>
#include <complex>
#include <limits>

#include <cublas_v2.h>
#if defined(TEST_COMPLEX) || defined(TEST_COMPLEX_DOUBLE)
#include <cuComplex.h>
#endif

using Scalar = std::complex<double>;
#if defined(TEST_FLOAT)
using Element = float;
#elif defined(TEST_DOUBLE)
using Element = double;
#elif defined(TEST_COMPLEX)
using Element = cuComplex;
#elif defined(TEST_COMPLEX_DOUBLE)
using Element = cuDoubleComplex;
#else
#error select TEST_FLOAT, TEST_DOUBLE, TEST_COMPLEX or TEST_COMPLEX_DOUBLE
#endif

constexpr int members = 2;
constexpr double pad = -71.0;

static inline Scalar
scalar(double real, [[maybe_unused]] double imag = 0.0)
{
#if defined(TEST_COMPLEX) || defined(TEST_COMPLEX_DOUBLE)
	return {real, imag};
#else
	return {real, 0.0};
#endif
}

static inline Element
element(Scalar value)
{
#if defined(TEST_COMPLEX_DOUBLE)
	return {value.real(), value.imag()};
#elif defined(TEST_COMPLEX)
	return make_cuComplex(static_cast<float>(value.real()),
	    static_cast<float>(value.imag()));
#else
	assert(value.imag() == 0.0);
	return static_cast<Element>(value.real());
#endif
}

static inline Scalar
value(Element stored)
{
#if defined(TEST_COMPLEX) || defined(TEST_COMPLEX_DOUBLE)
	return {stored.x, stored.y};
#else
	return {stored, 0.0};
#endif
}

static inline void
expect(Element stored, Scalar expected)
{
	// The tiny matrices incur rounding only in a few operations per output.
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	constexpr double tolerance = 0x1p-44;
#else
	constexpr double tolerance = 0x1p-16;
#endif
	assert(std::abs(value(stored) - expected) <= tolerance);
}

static inline Scalar
op_value(Scalar value, cublasOperation_t op)
{
	return op == CUBLAS_OP_C ? std::conj(value) : value;
}

static inline int
column_index(int row, int col, int leading)
{
	return row + col * leading;
}

#endif
