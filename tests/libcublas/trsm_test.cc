// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstring>
#include <limits>

#include "solver_numeric_fixture.h"

#if defined(TEST_FLOAT)
constexpr auto solve = cublasStrsm;
#elif defined(TEST_DOUBLE) && defined(TEST_BATCH)
constexpr auto solve = cublasDtrsmBatched;
#elif defined(TEST_DOUBLE)
constexpr auto solve = cublasDtrsm;
#elif defined(TEST_COMPLEX) && defined(TEST_BATCH)
constexpr auto solve = cublasCtrsmBatched;
#elif defined(TEST_COMPLEX)
constexpr auto solve = cublasCtrsm;
#elif defined(TEST_COMPLEX_DOUBLE) && defined(TEST_BATCH)
constexpr auto solve = cublasZtrsmBatched;
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto solve = cublasZtrsm;
#endif

constexpr int rows = 2, cols = 3;
constexpr int lda = cols + 1, ldb = rows + 1;
using Triangle = std::array<Element, lda * cols>;
using Rhs = std::array<Element, ldb * cols>;

struct Call {
	cublasHandle_t handle;
	cublasSideMode_t side;
	cublasFillMode_t uplo;
	cublasOperation_t op;
	cublasDiagType_t diag;
	int m = rows, n = cols, ald = lda, bld = ldb, batch = members;
	const Element *alpha;
	const Element *a;
	Element *b;
	const Element *const *a_array;
	Element *const *b_array;
};

static cublasStatus_t
invoke(const Call &x)
{
#if defined(TEST_BATCH)
	return solve(x.handle, x.side, x.uplo, x.op, x.diag, x.m, x.n, x.alpha,
	    x.a_array, x.ald, x.b_array, x.bld, x.batch);
#else
	return solve(x.handle, x.side, x.uplo, x.op, x.diag, x.m, x.n, x.alpha,
	    x.a, x.ald, x.b, x.bld);
#endif
}

static Scalar
triangular_value(const Call &x, int matrix, int i, int j)
{
	if (x.op != CUBLAS_OP_N)
		std::swap(i, j);
	if ((x.uplo == CUBLAS_FILL_MODE_UPPER && i > j) ||
	    (x.uplo == CUBLAS_FILL_MODE_LOWER && i < j))
		return 0.0;
	if (i == j && x.diag == CUBLAS_DIAG_UNIT)
		return 1.0;
	return op_value(value(x.a_array[matrix][column_index(i, j, lda)]),
	    x.op);
}

static Scalar
solution(int row, int col, int member)
{
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	// The perturbation is lost by a float-only solve of the double API.
	constexpr double perturbation = 0x1p-40;
#else
	constexpr double perturbation = 0.0;
#endif
	return scalar(1.0 + col + member - row + perturbation, row + member);
}

static void
prepare_matrix(Triangle &a, const Call &call, int member, int order,
    Element poison)
{
	a.fill(poison);
	for (int j = 0; j < order; j++)
		for (int i = 0; i < order; i++) {
			if (i == j && call.diag == CUBLAS_DIAG_NON_UNIT)
				a[column_index(i, j, lda)] =
				    element(scalar(2.0 + member + j, j));
			else if ((i < j && call.uplo == CUBLAS_FILL_MODE_UPPER) ||
			    (i > j && call.uplo == CUBLAS_FILL_MODE_LOWER))
				a[column_index(i, j, lda)] =
				    element(scalar(member + i + j, i - j));
		}
}

static void
prepare_rhs(Rhs &b, const Call &call, int member, int order)
{
	b.fill(element(scalar(pad)));
	for (int j = 0; j < cols; j++)
		for (int i = 0; i < rows; i++) {
			Scalar input{};
			for (int k = 0; k < order; k++)
				if (call.side == CUBLAS_SIDE_LEFT)
					input += triangular_value(call, member, i, k) *
					    solution(k, j, member);
				else
					input += solution(i, k, member) *
					    triangular_value(call, member, k, j);
			b[column_index(i, j, ldb)] = element(input / value(*call.alpha));
		}
}

static void
verify_rhs(const Rhs &b, int member, bool zero)
{
	for (int j = 0; j < cols; j++) {
		for (int i = 0; i < rows; i++)
			expect(b[column_index(i, j, ldb)],
			    zero ? scalar(0.0) : solution(i, j, member));
		expect(b[column_index(rows, j, ldb)], scalar(pad));
	}
}

static void
poison_rhs(Rhs &b, Element poison)
{
	for (int j = 0; j < cols; j++)
		for (int i = 0; i < rows; i++)
			b[column_index(i, j, ldb)] = poison;
}

static void
verify(cublasHandle_t handle, cublasSideMode_t side, cublasFillMode_t uplo,
    cublasOperation_t op, cublasDiagType_t diag)
{
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const Element poison = element(scalar(nan, nan));
#if defined(TEST_COMPLEX) || defined(TEST_COMPLEX_DOUBLE)
	const Element alpha = element(scalar(0.0, 1.0));
#else
	const Element alpha = element(scalar(2.0));
#endif
	const int order = side == CUBLAS_SIDE_LEFT ? rows : cols;
	Triangle triangular[members];
	Rhs rhs[members];
	const Element *a[] = {triangular[1].data(), triangular[0].data()};
	Element *b[] = {rhs[0].data(), rhs[1].data()};
	const Call call{.handle = handle, .side = side, .uplo = uplo, .op = op,
	    .diag = diag, .alpha = &alpha, .a = a[0], .b = b[0], .a_array = a,
	    .b_array = b};

	for (int member = 0; member < members; member++)
		prepare_matrix(triangular[member], call, member, order, poison);
	for (int member = 0; member < members; member++)
		prepare_rhs(rhs[member], call, member, order);

#if defined(TEST_BATCH)
	constexpr int active = members;
#else
	const Rhs unused = rhs[1];
	constexpr int active = 1;
#endif
	assert(invoke(call) == CUBLAS_STATUS_SUCCESS);
	for (int member = 0; member < active; member++)
		verify_rhs(rhs[member], member, false);

	const Element zero = element(scalar(0.0));
	Call zero_call = call;
	zero_call.alpha = &zero;
	zero_call.a = nullptr;
	zero_call.a_array = nullptr;
	for (Triangle &a_unused : triangular)
		a_unused.fill(poison);
	for (int member = 0; member < active; member++)
		poison_rhs(rhs[member], poison);
	assert(invoke(zero_call) == CUBLAS_STATUS_SUCCESS);
	for (int member = 0; member < active; member++)
		verify_rhs(rhs[member], member, true);

#if !defined(TEST_BATCH)
	for (size_t i = 0; i < unused.size(); i++)
		expect(rhs[1][i], value(unused[i]));
#endif
}

static void
check_rejected(const Call &call, const Rhs &b,
    cublasStatus_t status = CUBLAS_STATUS_INVALID_VALUE)
{
	assert(invoke(call) == status);
	for (Element x : b)
		expect(x, scalar(pad));
}

static void
invalid_shape(const Call &good, const Rhs &rhs)
{
	Call bad = good;
	bad.handle = nullptr;
	check_rejected(bad, rhs, CUBLAS_STATUS_NOT_INITIALIZED);
	bad = good;
	constexpr int invalid_enum = -1;
	bad.side = static_cast<cublasSideMode_t>(invalid_enum);
	check_rejected(bad, rhs);
	bad = good;
	bad.uplo = CUBLAS_FILL_MODE_FULL;
	check_rejected(bad, rhs);
	bad = good;
	bad.op = CUBLAS_OP_CONJG;
	check_rejected(bad, rhs);
	bad = good;
	bad.diag = static_cast<cublasDiagType_t>(invalid_enum);
	check_rejected(bad, rhs);
	bad = good;
	bad.m = -1;
	check_rejected(bad, rhs);
	bad = good;
	bad.n = -1;
	check_rejected(bad, rhs);
	bad = good;
	bad.ald = cols - 1;
	check_rejected(bad, rhs);
	bad = good;
	bad.side = CUBLAS_SIDE_LEFT;
	bad.ald = rows - 1;
	check_rejected(bad, rhs);
	bad = good;
	bad.bld = rows - 1;
	check_rejected(bad, rhs);
	constexpr int int_limit = std::numeric_limits<int>::max();
	bad = good;
	bad.side = CUBLAS_SIDE_LEFT;
	bad.m = bad.ald = bad.bld = int_limit;
	check_rejected(bad, rhs);
	bad = good;
	bad.side = CUBLAS_SIDE_LEFT;
	bad.n = bad.bld = int_limit;
	check_rejected(bad, rhs);
	bad = good;
	bad.m = 0;
	check_rejected(bad, rhs, CUBLAS_STATUS_SUCCESS);
	bad = good;
	bad.n = 0;
	check_rejected(bad, rhs, CUBLAS_STATUS_SUCCESS);
}

static void
invalid_storage(const Call &good, const Rhs &rhs)
{
	Call bad;
	bad = good;
	bad.alpha = nullptr;
	check_rejected(bad, rhs);
	bad = good;
	bad.a = nullptr;
	bad.a_array = nullptr;
	check_rejected(bad, rhs);
	bad = good;
	bad.b = nullptr;
	bad.b_array = nullptr;
	check_rejected(bad, rhs);
#if defined(TEST_BATCH)
	bad = good;
	bad.batch = -1;
	check_rejected(bad, rhs);
	bad.batch = 0;
	check_rejected(bad, rhs, CUBLAS_STATUS_SUCCESS);
	const Element *null_a_member[members] = {good.a_array[0], nullptr};
	const Element *valid_a_members[members] = {good.a_array[0], good.a_array[0]};
	Rhs second_rhs{};
	Element *null_b_member[members] = {good.b_array[0], nullptr};
	Element *valid_b_members[members] = {good.b_array[0], second_rhs.data()};
	bad = good;
	bad.batch = members;
	bad.a_array = null_a_member;
	bad.b_array = valid_b_members;
	check_rejected(bad, rhs);
	bad.a_array = valid_a_members;
	bad.b_array = null_b_member;
	check_rejected(bad, rhs);
#endif
}

static void
invalid(cublasHandle_t handle)
{
	const Element alpha = element(scalar(1.0));
	const Triangle triangular{};
	Rhs rhs{};
	rhs.fill(element(scalar(pad)));
	const Element *a[] = {triangular.data()};
	Element *b[] = {rhs.data()};
	const Call good{.handle = handle, .side = CUBLAS_SIDE_RIGHT,
	    .uplo = CUBLAS_FILL_MODE_UPPER, .op = CUBLAS_OP_N,
	    .diag = CUBLAS_DIAG_NON_UNIT, .batch = 1, .alpha = &alpha,
	    .a = a[0], .b = b[0], .a_array = a, .b_array = b};

	invalid_shape(good, rhs);
	invalid_storage(good, rhs);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	check_rejected(good, rhs, CUBLAS_STATUS_NOT_SUPPORTED);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
}

#if (defined(TEST_COMPLEX) || defined(TEST_COMPLEX_DOUBLE)) && !defined(TEST_BATCH)
static void
check_complex_division(cublasHandle_t handle)
{
	constexpr int cell = 1;
	// Their squares underflow or overflow in the result's precision.
#if defined(TEST_COMPLEX_DOUBLE)
	constexpr double small = 0x1p-900, large = 0x1p900;
#else
	constexpr double small = 0x1p-100, large = 0x1p100;
#endif
	const Element one = element(scalar(1.0));

	for (double magnitude : {small, large}) {
		const Element a = element(scalar(magnitude, magnitude));
		Element b = element(scalar(magnitude, -magnitude));

		assert(solve(handle, CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_LOWER,
		    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, cell, cell, &one, &a,
		    cell, &b, cell) == CUBLAS_STATUS_SUCCESS);
		expect(b, scalar(0.0, -1.0));
	}
#if defined(TEST_COMPLEX_DOUBLE)
	// One common scale on both denominator components loses the small one.
	constexpr double diagonal_real = 0x1p500, diagonal_imag = 0x1p-600;
	constexpr double quotient_real = 0x1p400, quotient_imag = -0x1p-700;
	const Element a = element(scalar(diagonal_real, diagonal_imag));
	Element b = element(scalar(large));

	assert(solve(handle, CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_LOWER,
	    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, cell, cell, &one, &a,
	    cell, &b, cell) == CUBLAS_STATUS_SUCCESS);
	assert(b.x == quotient_real && b.y == quotient_imag);
#endif
}
#endif

static void
unavailable(cublasHandle_t handle)
{
	constexpr int cell = 1;
	const Element alpha = element(scalar(1.0));
	const Element a = element(scalar(1.0));
	Element b = element(scalar(pad));

#if defined(TEST_BATCH)
	const Element *a_array[] = {&a};
	Element *b_array[] = {&b};
	assert(solve(handle, CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_LOWER,
	    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, cell, cell, &alpha, a_array,
	    cell, b_array, cell, cell) == CUBLAS_STATUS_NOT_SUPPORTED);
#else
	assert(solve(handle, CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_LOWER,
	    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, cell, cell, &alpha, &a,
	    cell, &b, cell) == CUBLAS_STATUS_NOT_SUPPORTED);
#endif
	expect(b, scalar(pad));
}

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		unavailable(handle);
		assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
		return (0);
	}
	invalid(handle);
#if (defined(TEST_COMPLEX) || defined(TEST_COMPLEX_DOUBLE)) && !defined(TEST_BATCH)
	check_complex_division(handle);
#endif
	for (auto side : {CUBLAS_SIDE_LEFT, CUBLAS_SIDE_RIGHT})
		for (auto uplo : {CUBLAS_FILL_MODE_LOWER, CUBLAS_FILL_MODE_UPPER})
			for (auto op : {CUBLAS_OP_N, CUBLAS_OP_T, CUBLAS_OP_C})
				for (auto diag : {CUBLAS_DIAG_NON_UNIT, CUBLAS_DIAG_UNIT})
					verify(handle, side, uplo, op, diag);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
