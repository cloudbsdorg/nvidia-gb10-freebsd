// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>

#include "solver_numeric_fixture.h"

#ifdef TEST_TRIANGULAR_VECTOR_DEVICE
#include "solver_device_fixture.h"
#endif

#ifdef TEST_TRMV
#define TRIANGULAR_VECTOR_API(prefix) cublas ## prefix ## trmv
#else
#define TRIANGULAR_VECTOR_API(prefix) cublas ## prefix ## trsv
#endif

#if defined(TEST_FLOAT)
constexpr auto triangular_vector = TRIANGULAR_VECTOR_API(S);
#elif defined(TEST_DOUBLE)
constexpr auto triangular_vector = TRIANGULAR_VECTOR_API(D);
#elif defined(TEST_COMPLEX)
constexpr auto triangular_vector = TRIANGULAR_VECTOR_API(C);
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto triangular_vector = TRIANGULAR_VECTOR_API(Z);
#endif

#undef TRIANGULAR_VECTOR_API

constexpr int order = 3;
constexpr int leading = order + 1;
constexpr int gap_stride = 2;
using Matrix = std::array<Element, leading * order>;
using Vector = std::array<Element, 1 + (order - 1) * gap_stride>;

struct Case {
	cublasFillMode_t fill;
	cublasOperation_t operation;
	cublasDiagType_t diagonal;
	int stride;
};

constexpr Case cases[] = {
	{CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, gap_stride},
	{CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, -gap_stride},
	{CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_T, CUBLAS_DIAG_UNIT, -gap_stride},
	{CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_C, CUBLAS_DIAG_NON_UNIT, -gap_stride},
};

static int
physical_index(const Case &c, int i)
{
	return c.stride > 0 ? i * c.stride : (i - (order - 1)) * c.stride;
}

static bool
stored(const Case &test, int row, int col)
{
	return test.fill == CUBLAS_FILL_MODE_LOWER ? row >= col : row <= col;
}

// Apply the matrix to a separate input so the oracle cannot share an overwrite bug.
static Vector
product(const Case &test, const Matrix &a, const Vector &input)
{
	Vector result = input;

	for (int i = 0; i < order; i++) {
		Scalar sum{};
		for (int j = 0; j < order; j++) {
			int row = i, col = j;

			if (test.operation != CUBLAS_OP_N)
				std::swap(row, col);
			if (!stored(test, row, col))
				continue;
			const Scalar coefficient = row == col && test.diagonal == CUBLAS_DIAG_UNIT ?
			    scalar(1) : op_value(value(a[column_index(row, col, leading)]),
			    test.operation);
			sum += coefficient * value(input[physical_index(test, j)]);
		}
		result[physical_index(test, i)] = element(sum);
	}
	return result;
}

static void
prepare(const Case &test, Matrix &a, Vector &x, Vector &expected)
{
	const auto poison = element(scalar(std::numeric_limits<double>::quiet_NaN()));
	const auto padding = element(scalar(pad));
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	constexpr double fraction = 0x1p-40;
#else
	constexpr double fraction = 0.0;
#endif
	const std::array seed{scalar(1 + fraction, -2), scalar(-3, 4), scalar(2, 1)};
	const std::array diagonal{scalar(2, 1), scalar(3, -1), scalar(4, 2)};
	Vector original;

	a.fill(poison);
	original.fill(padding);
	for (int i = 0; i < order; i++) {
		if (test.diagonal == CUBLAS_DIAG_NON_UNIT)
			a[column_index(i, i, leading)] = element(diagonal[i]);
		for (int j = 0; j < order; j++)
			if (i != j && stored(test, i, j))
				a[column_index(i, j, leading)] = element(scalar(1 + i + j, i - j));
		original[physical_index(test, i)] = element(seed[i]);
	}
#ifdef TEST_TRMV
	x = original;
	expected = product(test, a, original);
#else
	x = product(test, a, original);
	expected = original;
#endif
}

static cublasStatus_t
invoke(cublasHandle_t handle, const Case &test, const Element *a, Element *x)
{
	return triangular_vector(handle, test.fill, test.operation, test.diagonal,
	    order, a, leading, x, test.stride);
}

#ifdef TEST_TRMV
constexpr int shared_order = 2;
constexpr int shared_matrix_offset = 1;

static auto
shared_storage()
{
	return std::array{element(scalar(1)), element(scalar(2)), element(scalar(3)),
	    element(scalar(0)), element(scalar(4))};
}

struct RefusedAlias {
	cublasFillMode_t fill;
	cublasOperation_t operation;
	cublasDiagType_t diag;
	int matrix_offset, vector_offset, matrix_ld;
};

static void
expect_overlap_refused(cublasHandle_t handle, Element *shared)
{
	constexpr RefusedAlias cases[] = {
		// A(0,0) could be overwritten before the next row reads it.
		{CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT,
		    shared_matrix_offset, 0, shared_order},
		// A(1,0) is read even with an implicit unit diagonal.
		{CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_N, CUBLAS_DIAG_UNIT,
		    0, 1, shared_order},
		// The upper off-diagonal coefficient is still read after conjugation.
		{CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_C, CUBLAS_DIAG_UNIT,
		    0, 2, shared_order},
		// x starts at A(1,1) and extends beyond the matrix.
		{CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT,
		    0, 3, shared_order},
		// x touches a stored off-diagonal entry and the column's padding.
		{CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT,
		    0, 1, shared_order + 1}
	};

	for (const auto &test : cases)
		assert(triangular_vector(handle, test.fill, test.operation, test.diag,
		    shared_order, shared + test.matrix_offset, test.matrix_ld,
		    shared + test.vector_offset, 1) == CUBLAS_STATUS_INVALID_VALUE);
}
#endif

static void
expect_vector(const Vector &actual, const Vector &expected)
{
	for (size_t i = 0; i < actual.size(); ++i)
		expect(actual[i], value(expected[i]));
}

static void
check_invalid(cublasHandle_t handle, const Element *a, Element *x)
{
	const auto original = cases[0];
	const auto status = [&](cublasFillMode_t fill, cublasOperation_t op,
	    cublasDiagType_t diag, int n, const Element *matrix, int ld,
	    Element *vector, int stride) {
		return triangular_vector(handle, fill, op, diag, n, matrix, ld, vector, stride);
	};
	const auto valid_shape = [&](int n, const Element *matrix, int ld,
	    Element *vector, int stride) {
		return status(original.fill, original.operation, original.diagonal,
		    n, matrix, ld, vector, stride);
	};

	assert(invoke(nullptr, original, a, x) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(status(CUBLAS_FILL_MODE_FULL, original.operation, original.diagonal,
	    order, a, leading, x, gap_stride) == CUBLAS_STATUS_INVALID_VALUE);
	assert(status(original.fill, CUBLAS_OP_CONJG, original.diagonal,
	    order, a, leading, x, gap_stride) == CUBLAS_STATUS_INVALID_VALUE);
	constexpr int invalid_diag = 2;
	assert(status(original.fill, original.operation,
	    static_cast<cublasDiagType_t>(invalid_diag), order, a, leading, x,
	    gap_stride) == CUBLAS_STATUS_INVALID_VALUE);
	assert(valid_shape(-1, a, leading, x, gap_stride) == CUBLAS_STATUS_INVALID_VALUE);
	assert(valid_shape(order, a, order - 1, x, gap_stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(valid_shape(order, a, leading, x, 0) == CUBLAS_STATUS_INVALID_VALUE);
	assert(valid_shape(order, nullptr, leading, x, gap_stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(valid_shape(order, a, leading, nullptr, gap_stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);

	const auto end = std::numeric_limits<uintptr_t>::max() - (sizeof(Element) - 1);
	auto *wrapping = reinterpret_cast<Element *>(end);
	assert(valid_shape(order, wrapping, leading, x, gap_stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(valid_shape(order, a, leading, wrapping, -gap_stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	const int huge = std::numeric_limits<int>::max();
	assert(valid_shape(huge, a, huge, x, gap_stride) == CUBLAS_STATUS_INVALID_VALUE);

	assert(valid_shape(0, nullptr, 0, nullptr, gap_stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(valid_shape(0, nullptr, 1, nullptr, 0) == CUBLAS_STATUS_INVALID_VALUE);
	assert(valid_shape(0, nullptr, 1, nullptr, -gap_stride) == CUBLAS_STATUS_SUCCESS);
}

#ifndef TEST_TRIANGULAR_VECTOR_DEVICE
#ifdef TEST_TRMV
static void
check_shared_storage(cublasHandle_t handle)
{
	constexpr int shared_vector_offset = 2;
	constexpr int shared_diag_stride = shared_order + 1;
	auto overlap = shared_storage();
	const auto before = overlap;

	expect_overlap_refused(handle, overlap.data());
	assert(std::memcmp(overlap.data(), before.data(), sizeof(overlap)) == 0);

	// x occupies the unstored upper entry and a slot past the matrix.
	std::array inactive{element(scalar(2)), element(scalar(3)), element(scalar(1)),
	    element(scalar(4)), element(scalar(2))};
	assert(triangular_vector(handle, CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_N,
	    CUBLAS_DIAG_NON_UNIT, shared_order, inactive.data(), shared_order,
	    inactive.data() + shared_vector_offset, shared_order) == CUBLAS_STATUS_SUCCESS);
	expect(inactive[shared_vector_offset], scalar(2));
	expect(inactive.back(), scalar(11));

	// Unit diagonal entries are unreferenced and can hold the vector.
	std::array unit{element(scalar(2)), element(scalar(0)), element(scalar(3)),
	    element(scalar(4))};
	assert(triangular_vector(handle, CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_N,
	    CUBLAS_DIAG_UNIT, shared_order, unit.data(), shared_order, unit.data(),
	    shared_diag_stride) == CUBLAS_STATUS_SUCCESS);
	expect(unit.front(), scalar(14));
	expect(unit.back(), scalar(4));

	// Lower unit TRMV likewise permits aliasing the unread diagonal.
	unit = {element(scalar(2)), element(scalar(3)), element(scalar(0)),
	    element(scalar(4))};
	assert(triangular_vector(handle, CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_N,
	    CUBLAS_DIAG_UNIT, shared_order, unit.data(), shared_order, unit.data(),
	    shared_diag_stride) == CUBLAS_STATUS_SUCCESS);
	expect(unit.front(), scalar(2));
	expect(unit.back(), scalar(10));
}
#endif

static void
check_unscaled(cublasHandle_t handle)
{
	constexpr int cell = 1;
	const auto poison = element(scalar(std::numeric_limits<double>::quiet_NaN()));
	const int increment = std::numeric_limits<int>::min();
	Element x = element(scalar(std::numeric_limits<double>::infinity(), -0.0));

	assert(triangular_vector(handle, CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_C, CUBLAS_DIAG_UNIT,
	    cell, &poison, cell, &x, increment) == CUBLAS_STATUS_SUCCESS);
	assert(std::isinf(value(x).real()) && !std::signbit(value(x).real()));
#if defined(TEST_COMPLEX) || defined(TEST_COMPLEX_DOUBLE)
	assert(value(x).imag() == 0 && std::signbit(value(x).imag()));
#endif
}

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	Matrix a;
	Vector x, expected;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		prepare(cases[0], a, x, expected);
		const auto before = x;
		assert(invoke(handle, cases[0], a.data(), x.data()) ==
		    CUBLAS_STATUS_NOT_SUPPORTED);
		expect_vector(x, before);
	} else {
		for (const auto mode : {CUBLAS_POINTER_MODE_HOST, CUBLAS_POINTER_MODE_DEVICE}) {
			assert(cublasSetPointerMode(handle, mode) == CUBLAS_STATUS_SUCCESS);
			for (const auto &test : cases) {
				prepare(test, a, x, expected);
				const auto before = a;
				assert(invoke(handle, test, a.data(), x.data()) ==
				    CUBLAS_STATUS_SUCCESS);
				expect_vector(x, expected);
				assert(std::memcmp(a.data(), before.data(), sizeof(a)) == 0);
			}
			check_unscaled(handle);
		}
		const auto before = x;
		check_invalid(handle, a.data(), x.data());
		expect_vector(x, before);
#ifdef TEST_TRMV
		check_shared_storage(handle);
#endif
	}
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
#else
static void
check_device(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	for (const auto &test : cases) {
		Matrix a;
		Vector x, expected, actual;

		prepare(test, a, x, expected);
		auto *device_a = upload(a.data(), a.size(), stream);
		auto *device_x = upload(x.data(), x.size(), stream);
		assert(invoke(handle, test, device_a, device_x) == CUBLAS_STATUS_SUCCESS);
		receive(actual.data(), device_x, actual.size(), stream);
		expect_vector(actual, fake ? x : expected);
		Matrix actual_a;
		receive(actual_a.data(), device_a, actual_a.size(), stream);
		assert(std::memcmp(actual_a.data(), a.data(), sizeof(a)) == 0);
		assert(cudaFree(device_x) == cudaSuccess);
		assert(cudaFree(device_a) == cudaSuccess);
	}
}

static void
check_device_refusal(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	Matrix a;
	Vector x, expected, actual;

	prepare(cases[0], a, x, expected);
	auto *device_a = upload(a.data(), a.size(), stream);
	auto *device_x = upload(x.data(), x.size(), stream);
	check_invalid(handle, device_a, device_x);
#ifdef TEST_TRMV
	const auto original = shared_storage();
	auto storage = original;
	auto *device_shared = upload(storage.data(), storage.size(), stream);

	expect_overlap_refused(handle, device_shared);
	receive(storage.data(), device_shared, storage.size(), stream);
	assert(std::memcmp(storage.data(), original.data(), sizeof(storage)) == 0);
	assert(cudaFree(device_shared) == cudaSuccess);
#endif
	if (fake)
		expect_closed_stream_failure(handle, stream, [&] {
			return invoke(handle, cases[0], device_a, device_x);
		});
	receive(actual.data(), device_x, actual.size(), stream);
	expect_vector(actual, x);
	assert(cudaFree(device_x) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
}

#ifdef TEST_TRMV
static void
check_ordered_launches(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const auto &test = cases[0];
	Matrix a;
	Vector x, expected, actual;

	prepare(test, a, x, expected);
	auto *device_a = upload(a.data(), a.size(), stream);
	auto *device_x = upload(x.data(), x.size(), stream);
	assert(invoke(handle, test, device_a, device_x) == CUBLAS_STATUS_SUCCESS);
	assert(invoke(handle, test, device_a, device_x) == CUBLAS_STATUS_SUCCESS);
	receive(actual.data(), device_x, actual.size(), stream);
	expect_vector(actual, fake ? x : product(test, a, expected));
	assert(cudaFree(device_x) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
}
#endif

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, CUBLAS_POINTER_MODE_DEVICE,
	    {check_device, check_device_refusal,
#ifdef TEST_TRMV
	    check_ordered_launches,
#endif
	    });
}
#endif
