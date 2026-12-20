/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_QR_FIXTURE_H
#define CUBLAS_QR_FIXTURE_H

#include "solver_numeric_fixture.h"

#if defined(TEST_FLOAT)
constexpr auto qr_factor = cublasSgeqrfBatched;
#elif defined(TEST_DOUBLE)
constexpr auto qr_factor = cublasDgeqrfBatched;
#elif defined(TEST_COMPLEX)
constexpr auto qr_factor = cublasCgeqrfBatched;
#else
constexpr auto qr_factor = cublasZgeqrfBatched;
#endif

constexpr int max_rows = 4, cols = 3, leading = max_rows + 1;
constexpr int no_error = 0, untouched = -77;

struct QrMatrix {
	std::array<Element, leading * cols> packed;
	std::array<Element, cols + 1> tau;
};

static inline QrMatrix
make_input(int rows, bool rank_deficient)
{
	QrMatrix result;
	result.packed.fill(element(scalar(pad)));
	result.tau.fill(element(scalar(pad)));

	for (int c = 0; c < cols; c++)
		for (int r = 0; r < rows; r++)
			result.packed[column_index(r, c, leading)] =
			    rank_deficient && c == cols - 1 ?
			    element(scalar(0)) :
			    element(scalar(r == c ? 4 + r : 1 + r - c,
			    r + c - 1));
	return result;
}

static inline Scalar
reflector(const QrMatrix &factor, int row, int k)
{
	return row == k ? scalar(1) :
	    value(factor.packed[column_index(row, k, leading)]);
}

// Q = H(0) ... H(k-1). Starting from R, apply H in reverse order.
static inline void
apply_reflector(std::array<Scalar, leading * cols> &r, const QrMatrix &factor,
    int rows, int k, int col)
{
	Scalar dot{};
	for (int row = k; row < rows; row++)
		dot += std::conj(reflector(factor, row, k)) *
		    r[column_index(row, col, leading)];
	const Scalar scaled = value(factor.tau[k]) * dot;
	for (int row = k; row < rows; row++)
		r[column_index(row, col, leading)] -= reflector(factor, row, k) * scaled;
}

static inline void
check_reconstruction(const QrMatrix &factor, const QrMatrix &original, int rows)
{
	const int order = rows < cols ? rows : cols;
	std::array<Scalar, leading * cols> rebuilt{};

	for (int c = 0; c < cols; c++)
		for (int r = 0; r < rows && r <= c; r++)
			rebuilt[column_index(r, c, leading)] =
			    value(factor.packed[column_index(r, c, leading)]);
	for (int k = order - 1; k >= 0; k--)
		for (int c = 0; c < cols; c++)
			apply_reflector(rebuilt, factor, rows, k, c);
	for (int c = 0; c < cols; c++) {
		for (int r = 0; r < rows; r++)
			expect(element(rebuilt[column_index(r, c, leading)]),
			    value(original.packed[column_index(r, c, leading)]));
		for (int r = rows; r < leading; r++)
			expect(factor.packed[column_index(r, c, leading)], scalar(pad));
	}
	for (int k = order; k <= cols; k++)
		expect(factor.tau[k], scalar(pad));
}

static inline void
check_untouched(const QrMatrix &actual, const QrMatrix &initial)
{
	for (size_t i = 0; i < actual.packed.size(); i++)
		expect(actual.packed[i], value(initial.packed[i]));
	for (size_t i = 0; i < actual.tau.size(); i++)
		expect(actual.tau[i], value(initial.tau[i]));
}

#endif
