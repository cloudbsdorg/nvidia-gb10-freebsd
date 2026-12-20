// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstring>

#include "lu_test_fixture.h"

constexpr int order = 2, ld = order + 1;
using Matrix = std::array<Element, ld * order>;

static Matrix
matrix(Scalar a00, Scalar a10, Scalar a01, Scalar a11)
{
	return {element(a00), element(a10), element(scalar(pad)),
	    element(a01), element(a11), element(scalar(pad))};
}

static void
verify(cublasHandle_t handle, bool pivot)
{
	// The pivoted case moves row two to row one. The unpivoted fixture has
	// a nontrivial lower multiplier and no zero divisor.
	Matrix good = pivot ?
	    matrix(scalar(0.0), scalar(4.0, 1.0), scalar(2.0, -1.0),
	    scalar(6.0, 1.0)) :
	    matrix(scalar(4.0, 1.0), scalar(2.0, 0.5), scalar(2.0, -1.0),
	    scalar(6.0));
	Matrix singular = matrix(scalar(2.0), scalar(1.0), scalar(4.0),
	    scalar(2.0));
	Element *a[] = {good.data(), singular.data()};
	int positions[] = {untouched, untouched, untouched, untouched};
	int info[] = {untouched, untouched};

	assert(factorize(handle, order, a, ld, pivot ? positions : nullptr,
	    info, members) == CUBLAS_STATUS_SUCCESS);
	assert(info[0] == factorization_success);
	assert(info[1] == singular_second_diagonal);
	// Packed L and U must occupy the original matrix and respect the padding.
	const Matrix packed_good = pivot ?
	    matrix(scalar(4.0, 1.0), scalar(0.0), scalar(6.0, 1.0),
	    scalar(2.0, -1.0)) :
	    matrix(scalar(4.0, 1.0), scalar(0.5), scalar(2.0, -1.0),
	    scalar(5.0, 0.5));
	const Matrix packed_singular = matrix(scalar(2.0), scalar(0.5),
	    scalar(4.0), scalar(0.0));
	for (size_t i = 0; i < good.size(); i++) {
		expect(good[i], value(packed_good[i]));
		expect(singular[i], value(packed_singular[i]));
	}
	if (pivot) {
		assert(positions[0] == second_pivot_row);
		assert(positions[1] == second_pivot_row);
		assert(positions[order] == first_pivot_row);
		assert(positions[order + 1] == second_pivot_row);
	}
}

static void
verify_first_singular_diagonal(cublasHandle_t handle)
{
	constexpr int n = permutation_order, leading = permutation_ld;
	using Matrix = std::array<Element, leading * n>;
	Matrix a = {
	    element(scalar(0.0)), element(scalar(0.0)), element(scalar(0.0)),
	    element(scalar(pad)),
	    element(scalar(1.0)), element(scalar(4.0)), element(scalar(2.0)),
	    element(scalar(pad)),
	    element(scalar(2.0)), element(scalar(1.0)), element(scalar(3.0)),
	    element(scalar(pad))
	};
	const Matrix original = a;
	Element *array[] = {a.data()};
	int info = untouched;

	assert(factorize(handle, n, array, leading, nullptr, &info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == singular_first_diagonal);
	// The trailing block remains available to reconstruct U after a zero pivot.
	for (size_t i = 0; i < a.size(); i++)
		expect(a[i], value(original[i]));
}

static void
verify_two_swaps(cublasHandle_t handle)
{
	constexpr int n = permutation_order, leading = permutation_ld;
	std::array<Element, leading * n> a;
	a.fill(element(scalar(pad)));
	for (int col = 0; col < n; col++)
		for (int row = 0; row < n; row++)
			a[column_index(row, col, leading)] =
			    element(scalar(row == (col + 1) % n));
	Element *array[] = {a.data()};
	std::array<int, n> pivots;
	pivots.fill(untouched);
	int info = untouched;

	assert(factorize(handle, n, array, leading, pivots.data(), &info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == factorization_success);
	assert(pivots == cyclic_pivots);
	for (int col = 0; col < n; col++) {
		for (int row = 0; row < n; row++)
			expect(a[column_index(row, col, leading)], scalar(row == col));
		expect(a[column_index(n, col, leading)], scalar(pad));
	}
}

static void
verify_division(cublasHandle_t handle)
{
#if defined(TEST_DOUBLE)
	// A multiplier increment that would disappear in an FP32 divide.
	constexpr double perturbation = 0x1p-40;
	Matrix a = matrix(scalar(4.0), scalar(1.0 + perturbation),
	    scalar(0.0), scalar(2.0));
	const Scalar ratio = scalar(0.25 + perturbation / 4.0);
	const Scalar trailing = scalar(2.0);
#elif defined(TEST_COMPLEX)
	Matrix a = matrix(scalar(0.0, 2.0), scalar(1.0),
	    scalar(2.0), scalar(3.0));
	const Scalar ratio = scalar(0.0, -0.5);
	const Scalar trailing = scalar(3.0, 1.0);
#else
	Matrix a = matrix(scalar(4.0), scalar(1.0), scalar(0.0), scalar(2.0));
	const Scalar ratio = scalar(0.25), trailing = scalar(2.0);
#endif
	Element *array[] = {a.data()};
	int info = untouched;

	assert(factorize(handle, order, array, ld, nullptr, &info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == factorization_success);
	expect(a[column_index(1, 0, ld)], ratio);
	expect(a[column_index(1, 1, ld)], trailing);
}

static void
invalid(cublasHandle_t handle)
{
	Matrix a = matrix(scalar(1.0), scalar(0.0), scalar(0.0), scalar(1.0));
	const Matrix initial = a;
	Element *array[] = {a.data()};
	int positions[] = {untouched, untouched};
	int info = untouched;

	assert(factorize(nullptr, order, array, ld, positions, &info, 1) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(info == untouched);
	constexpr int negative_order = -1, negative_batch = -1;
	assert(factorize(handle, negative_order, array, ld, positions, &info, 1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(info == invalid_order_argument);
	assert(factorize(handle, order, array, order - 1, positions, &info, 1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(info == invalid_leading_argument);
	constexpr int int_limit = std::numeric_limits<int>::max();
	assert(factorize(handle, int_limit, array, int_limit, positions, &info, 1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(info == invalid_leading_argument);
	assert(factorize(handle, order, nullptr, ld, positions, &info, 1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(info == invalid_matrix_argument);
	assert(factorize(handle, order, array, ld, positions, nullptr, 1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(factorize(handle, order, array, ld, positions, &info, negative_batch) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(info == invalid_matrix_argument);
	assert(factorize(handle, order, array, ld, positions, &info, 0) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == invalid_matrix_argument);
	assert(factorize(handle, 0, nullptr, 1, nullptr, &info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == factorization_success);
	for (size_t i = 0; i < a.size(); i++)
		expect(a[i], value(initial[i]));
	assert(positions[0] == untouched && positions[1] == untouched);
}

static void
reject_missing_member(cublasHandle_t handle)
{
	Matrix a = matrix(scalar(2), scalar(1), scalar(0), scalar(1));
	const Matrix initial = a;
	Element *array[members] = {a.data(), nullptr};
	int positions[members * order] = {untouched, untouched, untouched, untouched};
	int info[members] = {untouched, untouched};

	assert(factorize(handle, order, array, ld, positions, info, members) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	for (int diagnostic : info)
		assert(diagnostic == invalid_matrix_argument);
	for (int pivot : positions)
		assert(pivot == untouched);
	for (size_t i = 0; i < a.size(); i++)
		expect(a[i], value(initial[i]));
}

static void
check_unavailable(cublasHandle_t handle)
{
	Matrix a = matrix(scalar(1), scalar(0), scalar(0), scalar(1));
	Element *array[] = {a.data()};
	int positions[order] = {untouched, untouched};
	int info = untouched;

	assert(factorize(handle, order, array, ld, positions, &info, 1) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
#if defined(TEST_FLOAT)
	// This FP32 matrix extent fits, but n * batchSize pivot entries do not.
	// With no device kernel the rejected request cannot write InfoArray.
	constexpr int int_limit = std::numeric_limits<int>::max();
	constexpr int large_order = int_limit / 2 + 2;
	assert(factorize(handle, large_order, array, large_order, positions,
	    &info, int_limit) == CUBLAS_STATUS_INVALID_VALUE);
#endif
	assert(info == untouched);
	for (int pivot : positions)
		assert(pivot == untouched);
}

#if defined(TEST_COMPLEX_DOUBLE)
static void
verify_scaled_division(cublasHandle_t handle)
{
	for (double magnitude : {tiny_complex_divisor, large_complex_divisor}) {
		Matrix a = matrix(scalar(magnitude, magnitude),
		    scalar(magnitude, -magnitude), scalar(0.0), scalar(2.0));
		Element *array[] = {a.data()};
		int info = untouched;

		assert(factorize(handle, order, array, ld, nullptr, &info, 1) ==
		    CUBLAS_STATUS_SUCCESS);
		assert(info == factorization_success);
		expect(a[column_index(1, 0, ld)], scalar(0.0, -1.0));
		expect(a[column_index(1, 1, ld)], scalar(2.0));
	}
}

static void
verify_overflowing_pivot_norms(cublasHandle_t handle)
{
	// Both 1-norms exceed DBL_MAX. The larger pivot is in the second row.
	const Scalar top = scalar(0x1.cp1023, 0x1.8p1023);
	const Scalar bottom = scalar(0x1.ep1023, 0x1.ap1023);
	Matrix a = matrix(top, bottom, scalar(2.0), scalar(0.0));
	Element *array[] = {a.data()};
	int info = untouched;
	int pivots[order] = {untouched, untouched};

	assert(factorize(handle, order, array, ld, pivots, &info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == factorization_success);
	assert(pivots[0] == second_pivot_row && pivots[1] == second_pivot_row);
	expect(a[column_index(0, 0, ld)], bottom);
	expect(a[column_index(1, 1, ld)], scalar(2.0));
}
#endif

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		check_unavailable(handle);
	} else {
		invalid(handle);
		reject_missing_member(handle);
#if defined(TEST_COMPLEX_DOUBLE)
		verify_scaled_division(handle);
		verify_overflowing_pivot_norms(handle);
#endif
		verify(handle, true);
		verify(handle, false);
		verify_first_singular_diagonal(handle);
		verify_two_swaps(handle);
		verify_division(handle);
	}
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
