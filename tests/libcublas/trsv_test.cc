// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cmath>
#include <cstdint>
#include <cstring>

#include "solver_numeric_fixture.h"

#ifdef TEST_TRSV_DEVICE
#include "solver_device_fixture.h"
#endif

#if defined(TEST_FLOAT)
constexpr auto solve = cublasStrsv;
#elif defined(TEST_DOUBLE)
constexpr auto solve = cublasDtrsv;
#elif defined(TEST_COMPLEX)
constexpr auto solve = cublasCtrsv;
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto solve = cublasZtrsv;
#endif

constexpr int order = 2;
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

static void
prepare(const Case &test, Matrix &a, Vector &x, Vector &expected)
{
	const auto poison = element(scalar(std::numeric_limits<double>::quiet_NaN()));
	const auto padding = element(scalar(pad));
	const int off_row = test.fill == CUBLAS_FILL_MODE_LOWER ? order - 1 : 0;
	const int off_col = order - 1 - off_row;
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	constexpr double fraction = 0x1p-40;
#else
	constexpr double fraction = 0.0;
#endif
	const std::array solution{scalar(1 + fraction, -2), scalar(-3, 4)};
	const std::array diagonal{scalar(2, 1), scalar(-1, 2)};
	const Scalar offdiag = scalar(3, -4);
	std::array<Scalar, order> rhs;

	a.fill(poison);
	a[column_index(off_row, off_col, leading)] = element(offdiag);
	for (int i = 0; i < order; ++i) {
		if (test.diagonal == CUBLAS_DIAG_NON_UNIT)
			a[column_index(i, i, leading)] = element(diagonal[i]);
		const Scalar coefficient = test.diagonal == CUBLAS_DIAG_UNIT ?
		    scalar(1) : op_value(diagonal[i], test.operation);
		rhs[i] = coefficient * solution[i];
	}
	const int row = test.operation == CUBLAS_OP_N ? off_row : off_col;
	const int col = order - 1 - row;
	rhs[row] += op_value(offdiag, test.operation) * solution[col];
	x.fill(padding);
	expected.fill(padding);
	for (int i = 0; i < order; ++i) {
		x[physical_index(test, i)] = element(rhs[i]);
		expected[physical_index(test, i)] = element(solution[i]);
	}
}

static cublasStatus_t
invoke(cublasHandle_t handle, const Case &test, const Element *a, Element *x)
{
	return solve(handle, test.fill, test.operation, test.diagonal,
	    order, a, leading, x, test.stride);
}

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
		return solve(handle, fill, op, diag, n, matrix, ld, vector, stride);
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

#ifndef TEST_TRSV_DEVICE
static void
check_unscaled(cublasHandle_t handle)
{
	constexpr int cell = 1;
	const auto poison = element(scalar(std::numeric_limits<double>::quiet_NaN()));
	const int increment = std::numeric_limits<int>::min();
	Element x = element(scalar(std::numeric_limits<double>::infinity(), -0.0));

	assert(solve(handle, CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_C, CUBLAS_DIAG_UNIT,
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
	if (fake)
		expect_closed_stream_failure(handle, stream, [&] {
			return invoke(handle, cases[0], device_a, device_x);
		});
	receive(actual.data(), device_x, actual.size(), stream);
	expect_vector(actual, x);
	assert(cudaFree(device_x) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, CUBLAS_POINTER_MODE_DEVICE,
	    {check_device, check_device_refusal});
}
#endif
