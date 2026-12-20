/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_GETRI_FIXTURE_H
#define CUBLAS_GETRI_FIXTURE_H

#include <cstdint>

#include "lu_test_fixture.h"

#if defined(TEST_FLOAT)
constexpr auto invert = cublasSgetriBatched;
#elif defined(TEST_DOUBLE)
constexpr auto invert = cublasDgetriBatched;
#elif defined(TEST_COMPLEX)
constexpr auto invert = cublasCgetriBatched;
#else
constexpr auto invert = cublasZgetriBatched;
#endif

constexpr int order = permutation_order, lda = order + 1, ldc = order + 2;
using Factor = std::array<Element, lda * order>;
using Inverse = std::array<Element, ldc * order>;

struct InverseBatchPointers {
	const Element *a[members];
	Element *c[members];
};

/* Reverse the member order in both host and device tests. Derive the
 * device addresses from the host layout without reading device memory. */
template<typename Batch>
static InverseBatchPointers
inverse_batch_pointers(Batch &layout, Batch *storage)
{
	const auto base = reinterpret_cast<std::uintptr_t>(&layout);
	const auto address = reinterpret_cast<std::uintptr_t>(storage);
	InverseBatchPointers pointers;

	for (int member = 0; member < members; member++) {
		const int index = members - 1 - member;
		const auto input =
		    reinterpret_cast<std::uintptr_t>(layout.a[index].data());
		const auto output =
		    reinterpret_cast<std::uintptr_t>(layout.c[index].data());

		pointers.a[member] =
		    reinterpret_cast<const Element *>(address + (input - base));
		pointers.c[member] =
		    reinterpret_cast<Element *>(address + (output - base));
	}
	return pointers;
}

struct InverseBatch {
	Factor a[members];
	Inverse c[members];
	int pivots[order * members];
	int info[members];
};

static inline Factor
make_factors(bool singular)
{
	Factor factor;
	factor.fill(element(scalar(pad)));

	for (int col = 0; col < order; col++) {
		for (int row = 0; row < order; row++) {
			const Scalar value = row == col ?
			    (singular && row != 0 ? scalar(0) : scalar(3 + row)) :
			    scalar(0.25 * (row + 1), 0.125 * (col - row));

			factor[column_index(row, col, lda)] = element(value);
		}
	}
	return factor;
}

static inline InverseBatch
make_inverse_batch()
{
	InverseBatch result = {
		.a = {make_factors(false), make_factors(true)},
		.c = {},
		.pivots = {first_pivot_row, second_pivot_row, third_pivot_row,
		    cyclic_pivots[0], cyclic_pivots[1], cyclic_pivots[2]},
		.info = {untouched, untouched},
	};

	for (auto &out : result.c)
		out.fill(element(scalar(pad)));
	return result;
}

static inline Scalar
original_entry(const Factor &factor, bool pivoted, int row, int col)
{
	// P exchanges rows (0,1), then (1,2). Undo it to recover A from LU.
	const int lu_row = pivoted ? (row + order - 1) % order : row;
	Scalar result{};

	for (int k = 0; k < order; k++) {
		const Scalar lower = lu_row < k ? Scalar{} : lu_row == k ?
		    Scalar{1} : value(factor[column_index(lu_row, k, lda)]);
		const Scalar upper = k > col ? Scalar{} :
		    value(factor[column_index(k, col, lda)]);
		result += lower * upper;
	}
	return result;
}

static inline void
check_inverse(const Factor &factor, const Inverse &inverse, bool pivoted)
{
	for (int col = 0; col < order; col++) {
		for (int row = 0; row < order; row++) {
			Scalar product{};

			for (int k = 0; k < order; k++)
				product += original_entry(factor, pivoted, row, k) *
				    value(inverse[column_index(k, col, ldc)]);
			expect(element(product), scalar(row == col));
		}
		for (int row = order; row < ldc; row++)
			expect(inverse[column_index(row, col, ldc)], scalar(pad));
	}
}

static inline void
check_inputs(const InverseBatch &before, const InverseBatch &after)
{
	for (int batch = 0; batch < members; batch++)
		for (size_t i = 0; i < before.a[batch].size(); i++)
			expect(after.a[batch][i], value(before.a[batch][i]));
	for (int i = 0; i < order * members; i++)
		assert(after.pivots[i] == before.pivots[i]);
}

static inline void
check_outputs(const InverseBatch &before, const InverseBatch &after,
    bool pivoted, bool fake)
{
	check_inputs(before, after);
	for (int member = fake ? 0 : 1; member < members; member++)
		for (Element cell : after.c[member])
			expect(cell, scalar(pad));
	assert(after.info[0] == (fake ? untouched : singular_second_diagonal));
	assert(after.info[1] == (fake ? untouched : factorization_success));
	if (!fake)
		check_inverse(before.a[0], after.c[0], pivoted);
}

#endif /* CUBLAS_GETRI_FIXTURE_H */
