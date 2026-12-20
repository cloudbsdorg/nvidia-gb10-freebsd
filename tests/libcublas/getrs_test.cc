// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstring>

#include "lu_test_fixture.h"

#if defined(TEST_FLOAT)
constexpr auto solve_factored = cublasSgetrsBatched;
#elif defined(TEST_DOUBLE)
constexpr auto solve_factored = cublasDgetrsBatched;
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto solve_factored = cublasZgetrsBatched;
#else
constexpr auto solve_factored = cublasCgetrsBatched;
#endif

constexpr int order = 2, right_sides = 3;
constexpr int lda = order + 1, ldb = order + 2;
constexpr int no_error = 0;
using Factor = std::array<Element, lda * order>;
using Rhs = std::array<Element, ldb * right_sides>;

static Factor
packed_factor(int member)
{
	// Strict lower is L with an implicit unit diagonal. The upper part is U.
	return {element(scalar(4.0 + member, 1.0)), element(scalar(0.5)),
	    element(scalar(pad)), element(scalar(2.0, -1.0)),
	    element(scalar(5.0 + member, 0.5)), element(scalar(pad))};
}

static Scalar
original_entry(const Factor &packed, bool swapped, int row, int col)
{
	if (swapped)
		row = order - 1 - row;
	Scalar entry{};
	for (int k = 0; k < order; k++) {
		const Scalar lower = row < k ? Scalar{} : row == k ? Scalar{1.0} :
		    value(packed[column_index(row, k, lda)]);
		const Scalar upper = k > col ? Scalar{} :
		    value(packed[column_index(k, col, lda)]);
		entry += lower * upper;
	}
	return entry;
}

static Scalar
solution(int row, int col, int member)
{
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	constexpr double perturbation = 0x1p-40;
#else
	constexpr double perturbation = 0.0;
#endif
	return scalar(1.0 + col + member - row + perturbation, row + member);
}

static void
verify(cublasHandle_t handle, cublasOperation_t op, bool pivot)
{
	const Factor factors[] = {packed_factor(0), packed_factor(1)};
	const Element *a[] = {factors[0].data(), factors[1].data()};
	const int positions[] = {second_pivot_row, second_pivot_row,
	    first_pivot_row, second_pivot_row};
	Rhs rhs[members];
	Element *b[] = {rhs[0].data(), rhs[1].data()};
	int info = untouched;

	for (int member = 0; member < members; member++) {
		rhs[member].fill(element(scalar(pad)));
		const bool swapped = pivot && member == 0;
		for (int j = 0; j < right_sides; j++)
			for (int i = 0; i < order; i++) {
				Scalar input{};
				for (int k = 0; k < order; k++) {
					const Scalar a_ik = op == CUBLAS_OP_N ?
					    original_entry(factors[member], swapped, i, k) :
					    original_entry(factors[member], swapped, k, i);
					input += op_value(a_ik, op) * solution(k, j, member);
				}
				b[member][column_index(i, j, ldb)] = element(input);
			}
	}

	assert(solve_factored(handle, op, order, right_sides, a, lda,
	    pivot ? positions : nullptr, b, ldb, &info, members) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == no_error);
	for (int member = 0; member < members; member++)
		for (int j = 0; j < right_sides; j++) {
			for (int i = 0; i < order; i++)
				expect(b[member][column_index(i, j, ldb)],
				    solution(i, j, member));
			for (int i = order; i < ldb; i++)
				expect(b[member][column_index(i, j, ldb)], scalar(pad));
		}
}

static void
verify_two_swaps(cublasHandle_t handle, cublasOperation_t op)
{
	constexpr int n = permutation_order, leading = permutation_ld;
	using Matrix = std::array<Element, leading * n>;
	Matrix factor;
	Matrix rhs;
	factor.fill(element(scalar(pad)));
	rhs.fill(element(scalar(pad)));
	for (int col = 0; col < n; col++)
		for (int row = 0; row < n; row++)
			factor[column_index(row, col, leading)] =
			    element(scalar(row == col));
	const Matrix original_factor = factor;
	for (int col = 0; col < n; col++)
		for (int row = 0; row < n; row++) {
			// A has its 1 in row (col + 1) mod n, with LU = I.
			const int original_row = op == CUBLAS_OP_N ?
			    (row + n - 1) % n : (row + 1) % n;
			rhs[column_index(row, col, leading)] =
			    element(solution(original_row, col, 0));
		}
	const Element *a[] = {factor.data()};
	Element *b[] = {rhs.data()};
	int info = untouched;

	assert(solve_factored(handle, op, n, n, a, leading,
	    cyclic_pivots.data(), b, leading, &info, 1) == CUBLAS_STATUS_SUCCESS);
	assert(info == no_error);
	for (int col = 0; col < n; col++) {
		for (int row = 0; row < n; row++)
			expect(rhs[column_index(row, col, leading)],
			    solution(row, col, 0));
		expect(rhs[column_index(n, col, leading)], scalar(pad));
	}
	for (size_t i = 0; i < factor.size(); i++)
		expect(factor[i], value(original_factor[i]));
}

#if defined(TEST_COMPLEX_DOUBLE)
static void
verify_scaled_division(cublasHandle_t handle)
{
	for (double scale : {tiny_complex_divisor, large_complex_divisor}) {
		const Element diagonal = element(scalar(scale, scale));
		const Element *a[] = {&diagonal};
		Element rhs = element(scalar(scale, -scale));
		Element *b[] = {&rhs};
		int info = untouched;

		// The right-hand side equals the conjugated diagonal.
		assert(solve_factored(handle, CUBLAS_OP_C, 1, 1, a, 1, nullptr,
		    b, 1, &info, 1) == CUBLAS_STATUS_SUCCESS);
		assert(info == no_error);
		expect(rhs, scalar(1.0));
	}
}
#endif

struct SolveFixture {
	const Factor factor = packed_factor(0);
	const Element *a[1] = {factor.data()};
	Rhs rhs;
	Element *b[1] = {rhs.data()};
	int info = untouched;

	SolveFixture()
	{
		rhs.fill(element(scalar(pad)));
	}

	void expect_unwritten() const
	{
		for (Element entry : rhs)
			expect(entry, scalar(pad));
	}
};

static void
invalid_arrays(cublasHandle_t handle)
{
	SolveFixture fixture;
	const Element *missing_a[] = {nullptr};
	Element *missing_b[] = {nullptr};
	constexpr int invalid_a = -5, invalid_b = -8;

	const auto check = [&](const Element *const *lhs, Element *const *out,
	    int expected_info) {
		fixture.info = untouched;
		assert(solve_factored(handle, CUBLAS_OP_N, order, right_sides,
		    lhs, lda, nullptr, out, ldb, &fixture.info, 1) ==
		    CUBLAS_STATUS_INVALID_VALUE);
		assert(fixture.info == expected_info);
	};

	assert(solve_factored(handle, CUBLAS_OP_N, order, right_sides, fixture.a, lda,
	    nullptr, fixture.b, ldb, nullptr, 1) == CUBLAS_STATUS_INVALID_VALUE);
	check(nullptr, fixture.b, invalid_a);
	check(missing_a, fixture.b, invalid_a);
	check(fixture.a, nullptr, invalid_b);
	check(fixture.a, missing_b, invalid_b);
	fixture.expect_unwritten();
}

static void
invalid(cublasHandle_t handle)
{
	SolveFixture fixture;

	assert(solve_factored(nullptr, CUBLAS_OP_N, order, right_sides, fixture.a, lda,
	    nullptr, fixture.b, ldb, &fixture.info, 1) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	// GETRS writes a host info value with the negative position of the
	// illegal arguments. Positions count from one, including the handle.
	enum InvalidArgument {
		invalid_operation = -2,
		invalid_order = -3,
		invalid_rhs_count = -4,
		invalid_lda = -6,
		invalid_ldb = -9,
		invalid_batch = -11
	};
	const auto check = [&](cublasOperation_t op, int n, int nrhs, int ald,
	    int bld, int batch, InvalidArgument expected_info) {
		fixture.info = untouched;
		assert(solve_factored(handle, op, n, nrhs, fixture.a, ald, nullptr, fixture.b,
		    bld, &fixture.info, batch) == CUBLAS_STATUS_INVALID_VALUE);
		assert(fixture.info == expected_info);
		fixture.expect_unwritten();
	};
	check(CUBLAS_OP_CONJG, order, right_sides, lda, ldb, 1, invalid_operation);
	check(CUBLAS_OP_N, -1, right_sides, lda, ldb, 1, invalid_order);
	check(CUBLAS_OP_N, order, -1, lda, ldb, 1, invalid_rhs_count);
	check(CUBLAS_OP_N, order, right_sides, order - 1, ldb, 1, invalid_lda);
	check(CUBLAS_OP_N, order, right_sides, lda, order - 1, 1, invalid_ldb);
	check(CUBLAS_OP_N, order, right_sides, lda, ldb, -1, invalid_batch);
	assert(solve_factored(handle, CUBLAS_OP_N, order, right_sides, fixture.a, lda,
	    nullptr, fixture.b, ldb, &fixture.info, 0) == CUBLAS_STATUS_SUCCESS);
	assert(solve_factored(handle, CUBLAS_OP_N, order, 0, fixture.a, lda,
	    nullptr, fixture.b, ldb, &fixture.info, 1) == CUBLAS_STATUS_SUCCESS);
	fixture.expect_unwritten();
}

static void
verify_large_spans(cublasHandle_t handle)
{
	constexpr int extreme = std::numeric_limits<int>::max();
	constexpr int invalid_lda = -6, invalid_ldb = -9;
	SolveFixture fixture;

	assert(solve_factored(handle, CUBLAS_OP_N, extreme, right_sides, fixture.a,
	    extreme, nullptr, fixture.b, extreme, &fixture.info, 1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(fixture.info == invalid_lda);
	assert(solve_factored(handle, CUBLAS_OP_N, order, extreme, fixture.a, lda,
	    nullptr, fixture.b, extreme, &fixture.info, 1) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(fixture.info == invalid_ldb);
#if defined(TEST_FLOAT)
	// This square FP32 factor fits while the combined pivot span overflows.
	constexpr int large_order = extreme / 2 + 2, invalid_pivots = -7;
	const int pivot = first_pivot_row;
	assert(solve_factored(handle, CUBLAS_OP_N, large_order, 1, fixture.a,
	    large_order, &pivot, fixture.b, large_order, &fixture.info, extreme) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(fixture.info == invalid_pivots);
#endif
	fixture.expect_unwritten();
}

static void
verify_without_device(cublasHandle_t handle)
{
	SolveFixture fixture;

	assert(solve_factored(handle, CUBLAS_OP_N, order, right_sides, fixture.a, lda,
	    nullptr, fixture.b, ldb, &fixture.info, 1) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	assert(fixture.info == no_error);
	fixture.expect_unwritten();
}

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		verify_without_device(handle);
		assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
		return 0;
	}
	invalid(handle);
	invalid_arrays(handle);
	verify_large_spans(handle);
#if defined(TEST_COMPLEX_DOUBLE)
	verify_scaled_division(handle);
#endif
	for (auto op : {CUBLAS_OP_N, CUBLAS_OP_T, CUBLAS_OP_C}) {
		verify(handle, op, true);
		verify(handle, op, false);
		verify_two_swaps(handle, op);
	}
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
