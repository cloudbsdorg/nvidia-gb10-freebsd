// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <climits>
#include <cstdint>
#include <cstring>

#include "matrix_request_fixture.h"
#include "solver_numeric_fixture.h"
#ifdef GER_TEST_DEVICE
#include "solver_device_fixture.h"
#endif

#if (defined(TEST_FLOAT) + defined(TEST_DOUBLE) + defined(TEST_COMPLEX) + \
    defined(TEST_COMPLEX_DOUBLE)) != 1
#error Select exactly one GER test type from TEST_FLOAT, TEST_DOUBLE, \
    TEST_COMPLEX, and TEST_COMPLEX_DOUBLE
#endif

#if defined(TEST_CONJUGATE) && !defined(TEST_COMPLEX) && !defined(TEST_COMPLEX_DOUBLE)
#error TEST_CONJUGATE requires TEST_COMPLEX or TEST_COMPLEX_DOUBLE
#endif

#if defined(TEST_FLOAT)
constexpr auto ger = cublasSger;
#elif defined(TEST_DOUBLE)
constexpr auto ger = cublasDger;
#elif defined(TEST_COMPLEX)
#if defined(TEST_CONJUGATE)
constexpr auto ger = cublasCgerc;
#else
constexpr auto ger = cublasCgeru;
#endif
#elif defined(TEST_COMPLEX_DOUBLE)
#if defined(TEST_CONJUGATE)
constexpr auto ger = cublasZgerc;
#else
constexpr auto ger = cublasZgeru;
#endif
#endif

constexpr int rows = 3, columns = 2, leading = rows + 2;
constexpr int x_step = 2, y_step = 3;
constexpr int x_storage = 1 + (rows - 1) * x_step;
constexpr int y_storage = 1 + (columns - 1) * y_step;

using Matrix = std::array<Element, leading * columns>;
using XVector = std::array<Element, x_storage>;
using YVector = std::array<Element, y_storage>;

struct Data {
	Matrix matrix;
	XVector x;
	YVector y;
	Element alpha;
};

struct Request {
	cublasHandle_t handle;
	const Element *alpha, *x, *y;
	Element *a;
	int m = rows, n = columns, lda = leading;
	int incx = -x_step, incy = y_step;

	cublasStatus_t run() const
	{
		return ger(handle, m, n, alpha, x, incx, y, incy, a, lda);
	}
};

static Data
input()
{
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	constexpr double fine = 0x1p-40;
#else
	constexpr double fine = 0.0;
#endif
	Data data;
	data.matrix.fill(element(scalar(pad)));
	data.x.fill(element(scalar(pad)));
	data.y.fill(element(scalar(pad)));
	data.alpha = element(scalar(-2, 1));
	for (int row = 0; row < rows; row++)
		data.x[row * x_step] = element(scalar(1 + row + fine, 2 - row));
	for (int col = 0; col < columns; col++) {
		data.y[col * y_step] = element(scalar(2 - col, -1 - col));
		for (int row = 0; row < rows; row++)
			data.matrix[column_index(row, col, leading)] =
			    element(scalar(row - col, row + col));
	}
	return data;
}

static int
vector_index(int index, int count, int step)
{
	return (step < 0 ? (count - 1 - index) * -step : index * step);
}

static Scalar
right_operand(Element input)
{
#if defined(TEST_CONJUGATE)
	return std::conj(value(input));
#else
	return value(input);
#endif
}

static void
check_result(const Data &original, const Matrix &actual, const Request &request)
{
	for (int col = 0; col < columns; col++) {
		const Scalar y = right_operand(original.y[
		    vector_index(col, columns, request.incy)]);

		for (int row = 0; row < rows; row++) {
			const int at = column_index(row, col, leading);
			const Scalar x = value(original.x[
			    vector_index(row, rows, request.incx)]);

			expect(actual[at], value(original.matrix[at]) +
			    value(original.alpha) * x * y);
		}
		for (int row = rows; row < leading; row++) {
			const int at = column_index(row, col, leading);

			assert(value(actual[at]) == value(original.matrix[at]));
		}
	}
}

static void
check_unchanged(const Matrix &before, const Matrix &after)
{
	assert(std::memcmp(before.data(), after.data(),
	    before.size() * sizeof(Element)) == 0);
}

#ifndef GER_TEST_DEVICE
static void
check_shapes(const Request &valid)
{
	check_matrix_request_shape(valid, &Request::run);
	Request request = valid;
	for (int Request::*step : { &Request::incx, &Request::incy }) {
		request = valid;
		request.*step = 0;
		assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
	}
	request = valid;
	request.lda = rows - 1;
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);

	request = valid;
	request.m = 0;
	request.lda = 0;
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_pointers(const Request &valid)
{
	constexpr uintptr_t last_address = std::numeric_limits<uintptr_t>::max();

	for (const Element *Request::*operand :
	    { &Request::alpha, &Request::x, &Request::y }) {
		Request request = valid;
		request.*operand = nullptr;
		assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
		request.*operand = reinterpret_cast<const Element *>(last_address);
		assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
	}
	Request request = valid;
	request.a = nullptr;
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
	request.a = reinterpret_cast<Element *>(last_address);
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_aliases(const Request &valid, const Data &original)
{
	Request request = valid;
	request.x = request.a;
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
	request = valid;
	request.y = request.a + 1;
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);

	Data padding = original;
	request = valid;
	request.a = padding.matrix.data();
	request.y = request.a + rows;
	request.incy = leading;
	for (int col = 0; col < columns; col++)
		padding.matrix[column_index(rows, col, leading)] =
		    original.y[col * y_step];

	Data expected = original;
	expected.matrix = padding.matrix;
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	check_result(expected, padding.matrix, valid);
}

static void
check_empty_and_zero(const Request &valid, const Data &original)
{
	Request request = valid;
	request.m = 0;
	request.lda = 1;
	request.x = request.y = nullptr;
	request.a = nullptr;
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	request.alpha = nullptr;
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
	request = valid;
	request.n = 0;
	request.x = request.y = nullptr;
	request.a = nullptr;
	assert(request.run() == CUBLAS_STATUS_SUCCESS);

	Data zero = original;
	constexpr double nan = std::numeric_limits<double>::quiet_NaN();
	zero.alpha = element(scalar(-0.0));
	zero.x.back() = element(scalar(nan));
	request = valid;
	request.a = zero.matrix.data();
	request.alpha = &zero.alpha;
	request.x = zero.x.data();
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	check_unchanged(original.matrix, zero.matrix);
}

static void
check_single_elements(cublasHandle_t handle, const Data &data)
{
	Element actual = data.matrix.front();
	const Request request{handle, &data.alpha, data.x.data(), data.y.data(),
	    &actual, 1, 1, 1, INT_MIN, INT_MIN};

	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	expect(actual, value(data.matrix.front()) + value(data.alpha) *
	    value(data.x.front()) * right_operand(data.y.front()));
}

int
main(int argc, char **argv)
{
	const Data before = input();
	Matrix actual = before.matrix;
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	Request request{handle, &before.alpha, before.x.data(), before.y.data(),
	    actual.data()};
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		assert(request.run() == CUBLAS_STATUS_NOT_SUPPORTED);
		check_unchanged(before.matrix, actual);
		assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
		return 0;
	}
	check_shapes(request);
	check_pointers(request);
	check_empty_and_zero(request, before);
	check_aliases(request, before);
	check_unchanged(before.matrix, actual);
	check_single_elements(handle, before);

	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	check_result(before, actual, request);
	actual = before.matrix;
	request.incx = x_step;
	request.incy = -y_step;
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	check_result(before, actual, request);

	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	actual = before.matrix;
	assert(request.run() == CUBLAS_STATUS_NOT_SUPPORTED);
	check_unchanged(before.matrix, actual);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
#else

static void
read_matrix(cudaStream_t stream, const Data &before, const Request &request,
    bool expect_unchanged)
{
	Matrix actual;

	receive(actual.data(), request.a, actual.size(), stream);
	if (expect_unchanged)
		check_unchanged(before.matrix, actual);
	else
		check_result(before, actual, request);
}

static void
run_device(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const Data before = input();
	const Element zero = element(scalar(0.0));
	Element *device_alpha = upload(&before.alpha, 1, stream);
	Element *x = upload(before.x.data(), before.x.size(), stream);
	Element *y = upload(before.y.data(), before.y.size(), stream);
	Element *a = upload(before.matrix.data(), before.matrix.size(), stream);
	Request request{handle, &before.alpha, x, y, a};
	const size_t matrix_bytes = before.matrix.size() * sizeof(Element);

	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	read_matrix(stream, before, request, fake);
	assert(cudaMemcpyAsync(a, before.matrix.data(), matrix_bytes,
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	const Request aliased_alpha{handle, a, x, y, a};
	assert(aliased_alpha.run() == CUBLAS_STATUS_INVALID_VALUE);
	request.alpha = device_alpha;
	request.incy = -y_step;
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	read_matrix(stream, before, request, fake);
	assert(cudaMemcpyAsync(a, before.matrix.data(), matrix_bytes,
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cudaMemcpyAsync(device_alpha, &zero, sizeof(zero),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	read_matrix(stream, before, request, true);
	if (fake)
		expect_closed_stream_failure(handle, stream, [&] { return request.run(); });

	for (void *allocation : { device_alpha, a, y, x })
		assert(cudaFree(allocation) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, run_device);
}
#endif
