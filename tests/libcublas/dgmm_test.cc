// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <climits>
#include <cstring>
#include <cstdio>

#include "solver_numeric_fixture.h"
#ifdef DGMM_TEST_DEVICE
#include "solver_device_fixture.h"
#endif

#if defined(TEST_FLOAT)
constexpr auto dgmm = cublasSdgmm;
#elif defined(TEST_DOUBLE)
constexpr auto dgmm = cublasDdgmm;
#elif defined(TEST_COMPLEX)
constexpr auto dgmm = cublasCdgmm;
#else
constexpr auto dgmm = cublasZdgmm;
#endif

constexpr int rows = 3, cols = 2, gap = 2;
constexpr int lda = rows + 1, ldc = rows + 2;
constexpr int diagonal_span = (rows - 1) * gap + 1;
using Matrix = std::array<Element, ldc * cols>;
using Diagonal = std::array<Element, diagonal_span>;

struct Layout {
	cublasSideMode_t side;
	int stride;
};

constexpr Layout left_reverse{CUBLAS_SIDE_LEFT, -gap};
constexpr Layout right_forward{CUBLAS_SIDE_RIGHT, gap};
constexpr Layout broadcast{CUBLAS_SIDE_LEFT, 0};

struct Data {
	Matrix matrix, output;
	Diagonal diagonal;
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
	data.output.fill(element(scalar(pad)));
	data.diagonal.fill(element(scalar(pad)));
	for (int col = 0; col < cols; col++)
		for (int row = 0; row < rows; row++)
			data.matrix[column_index(row, col, lda)] =
			    element(scalar(1 + row + col + fine, col - row));
	for (int i = 0; i < rows; i++)
		data.diagonal[i * gap] = element(scalar(2 + i, 1 - i));
	return data;
}

static int
diagonal_index(Layout layout, int row, int col)
{
	const bool left = layout.side == CUBLAS_SIDE_LEFT;
	const int index = left ? row : col;
	const int reversed = (left ? rows : cols) - 1 - index;

	return layout.stride < 0 ? reversed * -layout.stride : index * layout.stride;
}

static void
check_result(const Data &before, const Matrix &actual, Layout layout, int ld)
{
	for (int col = 0; col < cols; col++) {
		for (int row = 0; row < rows; row++) {
			const Scalar a = value(before.matrix[column_index(row, col, lda)]);
			const Scalar x = value(before.diagonal[diagonal_index(layout, row, col)]);

			expect(actual[column_index(row, col, ld)], a * x);
		}
		for (int row = rows; row < ld; row++)
			expect(actual[column_index(row, col, ld)], scalar(pad));
	}
}

#ifndef DGMM_TEST_DEVICE
struct Request {
	cublasHandle_t handle;
	const Element *a, *x;
	Element *c;
	Layout layout = left_reverse;
	int m = rows, n = cols, ald = lda, cld = ldc;

	cublasStatus_t invoke() const
	{
		return dgmm(handle, layout.side, m, n, a, ald, x, layout.stride, c, cld);
	}
};

static void
check_invalid(const Request &valid)
{
	Request request = valid;
	request.handle = nullptr;
	assert(request.invoke() == CUBLAS_STATUS_NOT_INITIALIZED);
	for (int Request::*dimension : {&Request::m, &Request::n}) {
		request = valid;
		request.*dimension = -1;
		assert(request.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	}
	for (int Request::*leading : {&Request::ald, &Request::cld}) {
		request = valid;
		request.*leading = rows - 1;
		assert(request.invoke() == CUBLAS_STATUS_INVALID_VALUE);
		request.n = INT_MAX;
		request.*leading = INT_MAX;
		assert(request.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	}
	request = valid;
	const int invalid_side = -1;
	request.layout.side = static_cast<cublasSideMode_t>(invalid_side);
	assert(request.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	request = valid;
	request.m = request.ald = request.cld = INT_MAX;
	request.n = 1;
	request.layout.stride = INT_MIN;
	assert(request.invoke() == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_pointers(const Request &valid, Element *matrix)
{
	for (const Element *Request::*operand : {&Request::a, &Request::x}) {
		Request request = valid;
		request.*operand = nullptr;
		assert(request.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	}
	Request request = valid;
	request.c = nullptr;
	assert(request.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	request.c = matrix;
	assert(request.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	request.c = matrix + 1;
	request.cld = request.ald;
	const auto matrix_overlap = request.invoke();
	request = valid;
	request.x = request.c;
	request.layout = broadcast;
	const auto diagonal_overlap = request.invoke();
	if (matrix_overlap != CUBLAS_STATUS_INVALID_VALUE ||
	    diagonal_overlap != CUBLAS_STATUS_INVALID_VALUE)
		std::fprintf(stderr, "DGMM overlap status: matrix=%d diagonal=%d\n",
		    matrix_overlap, diagonal_overlap);
	assert(matrix_overlap == CUBLAS_STATUS_INVALID_VALUE &&
	    diagonal_overlap == CUBLAS_STATUS_INVALID_VALUE);
	request.a = request.x = request.c = nullptr;
	request.n = 0;
	assert(request.invoke() == CUBLAS_STATUS_SUCCESS);
}

static void
check_single_diagonal(cublasHandle_t handle, const Data &data)
{
	Matrix output = data.output;
	Request request{handle, data.matrix.data(), data.diagonal.data(), output.data()};

	request.m = 1;
	request.layout.stride = INT_MIN;
	assert(request.invoke() == CUBLAS_STATUS_SUCCESS);
	const Scalar factor = value(data.diagonal.front());
	for (int col = 0; col < cols; col++) {
		expect(output[column_index(0, col, ldc)],
		    value(data.matrix[column_index(0, col, lda)]) * factor);
		for (int row = 1; row < ldc; row++)
			expect(output[column_index(row, col, ldc)], scalar(pad));
	}
}

static void
check_diagonal_in_padding(cublasHandle_t handle, const Data &data)
{
	Matrix output = data.output;
	output[column_index(rows, 0, ldc)] = data.diagonal[0];
	output[column_index(rows, 1, ldc)] = data.diagonal[gap];
	const Request request{handle, data.matrix.data(), &output[rows], output.data(),
	    {CUBLAS_SIDE_RIGHT, ldc}};

	assert(request.invoke() == CUBLAS_STATUS_SUCCESS);
	for (int col = 0; col < cols; col++) {
		const Scalar factor = value(data.diagonal[col * gap]);

		for (int row = 0; row < rows; row++)
			expect(output[column_index(row, col, ldc)],
			    value(data.matrix[column_index(row, col, lda)]) * factor);
		expect(output[column_index(rows, col, ldc)], factor);
	}
}

int
main(int argc, char **argv)
{
	const Data before = input();
	Data data = before;
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	Request request{handle, data.matrix.data(), data.diagonal.data(), data.output.data()};
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		assert(request.invoke() == CUBLAS_STATUS_NOT_SUPPORTED);
	} else {
		check_invalid(request);
		check_pointers(request, data.matrix.data());
		check_single_diagonal(handle, before);
		check_diagonal_in_padding(handle, before);
		for (const auto entry : data.output)
			expect(entry, scalar(pad));
		for (const Layout layout : {left_reverse, right_forward, broadcast}) {
			request.layout = layout;
			assert(request.invoke() == CUBLAS_STATUS_SUCCESS);
			check_result(before, data.output, layout, ldc);
		}
		request.c = data.matrix.data();
		request.cld = request.ald;
		request.layout = right_forward;
		assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
		    CUBLAS_STATUS_SUCCESS);
		assert(request.invoke() == CUBLAS_STATUS_SUCCESS);
		check_result(before, data.matrix, right_forward, lda);
	}
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
#else
static void
run_device(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const Data before = input();
	Element *a = upload(before.matrix.data(), before.matrix.size(), stream);
	const Element *x = upload(before.diagonal.data(), before.diagonal.size(), stream);
	Element *c = upload(before.output.data(), before.output.size(), stream);
	const auto scale = [&](Layout layout) {
		return dgmm(handle, layout.side, rows, cols, a, lda, x,
		    layout.stride, c, ldc);
	};

	for (const Layout layout : {left_reverse, right_forward, broadcast}) {
		const auto status = scale(layout);
		if (status != CUBLAS_STATUS_SUCCESS) {
			const char *reason = cudaNativeLastFailureReason();

			std::fprintf(stderr, "DGMM launch returned %d (%s)\n", status,
			    reason == nullptr ? "no runtime diagnostic" : reason);
		}
		assert(status == CUBLAS_STATUS_SUCCESS);
		Matrix actual;
		receive(actual.data(), c, actual.size(), stream);
		if (fake) {
			for (const auto entry : actual)
				expect(entry, scalar(pad));
		} else {
			check_result(before, actual, layout, ldc);
		}
	}
	assert(dgmm(handle, right_forward.side, rows, cols, a, lda, x,
	    right_forward.stride, a, lda) == CUBLAS_STATUS_SUCCESS);
	Matrix in_place;
	receive(in_place.data(), a, in_place.size(), stream);
	if (fake) {
		for (size_t i = 0; i < in_place.size(); i++)
			expect(in_place[i], value(before.matrix[i]));
		expect_closed_stream_failure(handle, stream, [&] { return scale(left_reverse); });
	} else {
		check_result(before, in_place, right_forward, lda);
	}
	const void *allocations[] = {a, x, c};
	for (const void *ptr : allocations)
		assert(cudaFree(const_cast<void *>(ptr)) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, CUBLAS_POINTER_MODE_DEVICE,
	    {run_device});
}
#endif
