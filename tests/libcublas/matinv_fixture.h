/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_MATINV_FIXTURE_H
#define CUBLAS_MATINV_FIXTURE_H

#include "getri_fixture.h"

#if defined(TEST_FLOAT)
constexpr auto invert_unfactored = cublasSmatinvBatched;
#elif defined(TEST_DOUBLE)
constexpr auto invert_unfactored = cublasDmatinvBatched;
#elif defined(TEST_COMPLEX)
constexpr auto invert_unfactored = cublasCmatinvBatched;
#else
constexpr auto invert_unfactored = cublasZmatinvBatched;
#endif

// The public MATINV API has a tighter order limit than GETRI.
constexpr int max_order = 32, invalid_max_order = max_order + 1;
constexpr int max_ld = max_order + 1;

struct MatinvBatch {
	Factor a[members];
	Inverse c[members];
	int info[members];
};

static inline Factor
unpivoted_upper()
{
	Factor u = make_factors(false);

	for (int col = 0; col < order; col++)
		for (int row = col + 1; row < order; row++)
			u[column_index(row, col, lda)] = element(scalar(0));
	return u;
}

static inline MatinvBatch
make_matinv_batch()
{
	MatinvBatch batch = {.a = {}, .c = {}, .info = {untouched, untouched}};
	const Factor u = unpivoted_upper();

	for (auto &matrix : batch.a)
		matrix.fill(element(scalar(pad)));
	for (auto &out : batch.c)
		out.fill(element(scalar(pad)));
	for (int col = 0; col < order; col++) {
		for (int row = 0; row < order; row++) {
			const int cell = column_index(row, col, lda);
			const int original_row = (row + order - 1) % order;

			// This input starts with a zero pivot and requires two swaps.
			batch.a[0][cell] = u[column_index(original_row, col, lda)];
			batch.a[1][cell] =
			    element(scalar(row == col && row != 1 ? 2 : 0));
		}
	}
	return batch;
}

static inline void
check_matinv_batch(const MatinvBatch &before, const MatinvBatch &after,
    bool untouched_batch)
{
	for (int member = 0; member < members; member++)
		for (size_t i = 0; i < after.a[member].size(); i++)
			expect(after.a[member][i], value(before.a[member][i]));
	for (int member = untouched_batch ? 0 : 1; member < members; member++)
		for (Element cell : after.c[member])
			expect(cell, scalar(pad));
	assert(after.info[0] ==
	    (untouched_batch ? untouched : singular_second_diagonal));
	assert(after.info[1] ==
	    (untouched_batch ? untouched : factorization_success));
	if (!untouched_batch)
		check_inverse(unpivoted_upper(), after.c[0], true);
}

struct MatinvBoundary {
	std::array<Element, max_ld * max_order> a, c;
	int info;
};

static inline int
cross_boundary(int row)
{
	if (row == 0)
		return max_order - 1;
	if (row == max_order - 1)
		return 0;
	return row;
}

static inline MatinvBoundary
make_boundary_matrix()
{
	MatinvBoundary data;
	data.a.fill(element(scalar(pad)));
	data.c.fill(element(scalar(pad)));
	data.info = untouched;

	for (int col = 0; col < max_order; col++)
		for (int row = 0; row < max_order; row++)
			data.a[column_index(row, col, max_ld)] =
			    element(scalar(cross_boundary(row) == col ? 2 : 0));
	return data;
}

static inline void
check_boundary_matrix(const MatinvBoundary &before, const MatinvBoundary &after,
    bool fake)
{
	assert(after.info == (fake ? untouched : factorization_success));
	for (size_t i = 0; i < after.a.size(); i++)
		expect(after.a[i], value(before.a[i]));
	for (int col = 0; col < max_order; col++) {
		for (int row = 0; row < max_order; row++) {
			const Scalar expected = fake ? scalar(pad) :
			    scalar(cross_boundary(row) == col ? 0.5 : 0);

			expect(after.c[column_index(row, col, max_ld)], expected);
		}
		expect(after.c[column_index(max_order, col, max_ld)], scalar(pad));
	}
}

#endif /* CUBLAS_MATINV_FIXTURE_H */
