// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "solver_numeric_fixture.h"
#ifdef GELS_TEST_DEVICE
#include "solver_device_fixture.h"
#endif

#if defined(TEST_FLOAT)
constexpr auto gels = cublasSgelsBatched;
#elif defined(TEST_DOUBLE)
constexpr auto gels = cublasDgelsBatched;
#elif defined(TEST_COMPLEX)
constexpr auto gels = cublasCgelsBatched;
#else
constexpr auto gels = cublasZgelsBatched;
#endif

constexpr int rows = 3, columns = 2, right_sides = 2;
constexpr int lda = rows + 1, ldc = rows + 2;
constexpr int untouched_info = -71;
enum Diagnostic {
	solved = 0,
	rank_deficient_second = 2,
	bad_rows = -3,
	bad_columns = -4,
	bad_right_sides = -5,
	bad_matrices = -6,
	bad_lda = -7,
	bad_rhs = -8,
	bad_ldc = -9,
	bad_batch = -12,
};

using Matrix = std::array<Element, lda * columns>;
using Rhs = std::array<Element, ldc * right_sides>;

struct Problem {
	Matrix a;
	Rhs c;
};

static Scalar
solution(int row, int col, int member)
{
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	constexpr double fine = 0x1p-40;
#else
	constexpr double fine = 0;
#endif
	return scalar(1.0 + row + col + member + fine, col - row);
}

static Scalar
residual(int row, const Matrix &matrix)
{
	if (row == 0)
		return scalar(1.0);
	if (row == 1)
		return -std::conj(value(matrix[0])) / std::conj(value(matrix[1]));
	return {};
}

static Problem
make_problem(int member, bool deficient = false)
{
	Problem data;
	data.a.fill(element(scalar(pad)));
	data.c.fill(element(scalar(pad)));
	data.a[column_index(0, 0, lda)] = element(scalar(1.0, 1.0));
	data.a[column_index(1, 0, lda)] = element(scalar(1.0, -1.0));
	data.a[column_index(2, 0, lda)] = element(scalar(0.0));
	data.a[column_index(0, 1, lda)] = element(scalar(0.0));
	data.a[column_index(1, 1, lda)] = element(scalar(0.0));
	data.a[column_index(2, 1, lda)] =
	    element(deficient ? Scalar{} : scalar(2.0 + member, 1.0));
	for (int col = 0; col < right_sides; col++)
		for (int row = 0; row < rows; row++) {
			Scalar input = residual(row, data.a);

			for (int k = 0; k < columns; k++)
				input += value(data.a[column_index(row, k, lda)]) *
				    solution(k, col, member);
			data.c[column_index(row, col, ldc)] = element(input);
		}
	return data;
}

static void
check_solution(const Rhs &c, int member)
{
	for (int col = 0; col < right_sides; col++) {
		for (int row = 0; row < columns; row++)
			expect(c[column_index(row, col, ldc)], solution(row, col, member));
		const double residual_norm = std::abs(value(c[column_index(columns,
		    col, ldc)]));
		expect(element(scalar(residual_norm)), scalar(std::sqrt(2.0)));
		for (int row = rows; row < ldc; row++)
			expect(c[column_index(row, col, ldc)], scalar(pad));
	}
}

#ifndef GELS_TEST_DEVICE
struct Request {
	cublasHandle_t handle;
	Element *const *a;
	Element *const *c;
	int *info;
	int *device_info;
	cublasOperation_t op = CUBLAS_OP_N;
	int m = rows, n = columns, nrhs = right_sides;
	int ald = lda, cld = ldc, batch = members;
};

static cublasStatus_t
invoke(const Request &r)
{
	return gels(r.handle, r.op, r.m, r.n, r.nrhs, r.a, r.ald, r.c,
	    r.cld, r.info, r.device_info, r.batch);
}

static void
check_invalid(const Request &call)
{
	struct ShapeError { int Request::*field; int input; Diagnostic code; };
	const ShapeError invalid[] = {
		{ &Request::m, -1, bad_rows },
		{ &Request::n, -1, bad_columns },
		{ &Request::nrhs, -1, bad_right_sides },
		{ &Request::ald, 0, bad_lda },
		{ &Request::cld, 0, bad_ldc },
		{ &Request::batch, -1, bad_batch },
	};
	for (const auto &test : invalid) {
		Request rejected = call;
		rejected.*test.field = test.input;
		assert(invoke(rejected) == CUBLAS_STATUS_INVALID_VALUE);
		assert(*call.info == test.code);
	}

	Request rejected = call;
	rejected.handle = nullptr;
	assert(invoke(rejected) == CUBLAS_STATUS_NOT_INITIALIZED);
	rejected = call;
	rejected.info = nullptr;
	assert(invoke(rejected) == CUBLAS_STATUS_INVALID_VALUE);
	rejected = call;
	rejected.op = CUBLAS_OP_T;
	assert(invoke(rejected) == CUBLAS_STATUS_NOT_SUPPORTED);
	rejected = call;
	rejected.n = rows + 1;
	assert(invoke(rejected) == CUBLAS_STATUS_NOT_SUPPORTED);
	rejected = call;
	rejected.a = nullptr;
	assert(invoke(rejected) == CUBLAS_STATUS_INVALID_VALUE);
	assert(*call.info == bad_matrices);
	rejected = call;
	rejected.c = nullptr;
	assert(invoke(rejected) == CUBLAS_STATUS_INVALID_VALUE);
	assert(*call.info == bad_rhs);

	Element *missing_member[] = {call.a[0], nullptr};
	rejected = call;
	rejected.a = missing_member;
	assert(invoke(rejected) == CUBLAS_STATUS_INVALID_VALUE);
	assert(*call.info == bad_matrices);
	rejected = call;
	rejected.c = missing_member;
	assert(invoke(rejected) == CUBLAS_STATUS_INVALID_VALUE);
	assert(*call.info == bad_rhs);

	rejected = call;
	rejected.m = rejected.n = rejected.ald = INT_MAX;
	assert(invoke(rejected) == CUBLAS_STATUS_INVALID_VALUE);
	assert(*call.info == bad_lda);
	rejected = call;
	rejected.nrhs = rejected.cld = INT_MAX;
	assert(invoke(rejected) == CUBLAS_STATUS_INVALID_VALUE);
	assert(*call.info == bad_ldc);

	Request empty = call;
	empty.batch = 0;
	empty.a = empty.c = nullptr;
	assert(invoke(empty) == CUBLAS_STATUS_SUCCESS);
	assert(*call.info == solved);

	empty.batch = call.batch;
	empty.nrhs = 0;
	assert(invoke(empty) == CUBLAS_STATUS_SUCCESS);
	for (int i = 0; i < members; i++) {
		assert(empty.device_info[i] == solved);
		empty.device_info[i] = untouched_info;
	}
	empty.device_info = nullptr;
	assert(invoke(empty) == CUBLAS_STATUS_SUCCESS);
}

#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
static void
check_wide_rhs(cublasHandle_t handle)
{
	constexpr double large = std::numeric_limits<double>::max() * 0.75;
	constexpr double tiny = std::numeric_limits<double>::min();
	constexpr int matrix_rows = 3, residual_tail = matrix_rows - 1;
	Element a[] = {element(scalar(0)), element(scalar(large)), element(scalar(0))};
	Element c[] = {a[1], a[1], element(scalar(tiny))};
	Element *matrices[] = {a};
	Element *right_hand_sides[] = {c};
	int info = untouched_info;
	int device_info = untouched_info;

	const Request call{handle, matrices, right_hand_sides, &info, &device_info,
	    CUBLAS_OP_N, matrix_rows, 1, 1, matrix_rows, matrix_rows, 1};
	assert(invoke(call) == CUBLAS_STATUS_SUCCESS);
	assert(info == solved && device_info == solved);
	expect(c[0], scalar(1.0));
	assert(value(c[residual_tail]) == scalar(tiny));
}
#endif

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	Problem data[] = {make_problem(0), make_problem(1)};
	Element *a[] = {data[0].a.data(), data[1].a.data()};
	Element *c[] = {data[0].c.data(), data[1].c.data()};
	int info = untouched_info;
	int device_info[] = {untouched_info, untouched_info};

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	const Request call{handle, a, c, &info, device_info};
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		assert(invoke(call) == CUBLAS_STATUS_NOT_SUPPORTED);
	} else {
		check_invalid(call);
		assert(invoke(call) == CUBLAS_STATUS_SUCCESS);
		assert(info == solved);
		for (int i = 0; i < members; i++) {
			assert(device_info[i] == solved);
			check_solution(data[i].c, i);
			for (int j = 0; j < columns; j++)
				expect(data[i].a[column_index(rows, j, lda)], scalar(pad));
		}
		data[0] = make_problem(0);
		data[1] = make_problem(1, true);
		assert(invoke(call) == CUBLAS_STATUS_SUCCESS);
		assert(device_info[0] == solved);
		assert(device_info[1] == rank_deficient_second);
		data[0] = make_problem(0);
		data[1] = make_problem(1);
		Request optional_info = call;
		optional_info.device_info = nullptr;
		assert(invoke(optional_info) == CUBLAS_STATUS_SUCCESS);
		check_solution(data[0].c, 0);
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
		check_wide_rhs(handle);
#endif
	}
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
#else
static void
run_device_case(cublasHandle_t handle, cudaStream_t stream, bool fake,
    bool deficient)
{
	const Problem initial = make_problem(0, deficient);
	Element *a = upload(initial.a.data(), initial.a.size(), stream);
	Element *c = upload(initial.c.data(), initial.c.size(), stream);
	Element **a_array = upload(a, stream);
	Element **c_array = upload(c, stream);
	int *device_info = upload(untouched_info, stream);
	int info = untouched_info;
	Rhs out;
	const auto solve = [&] {
		return gels(handle, CUBLAS_OP_N, rows, columns, right_sides,
		    a_array, lda, c_array, ldc, &info, device_info, 1);
	};

	const auto status = solve();
	if (status != CUBLAS_STATUS_SUCCESS) {
		const char *reason = cudaNativeLastFailureReason();

		std::fprintf(stderr, "GELS launch returned %d (%s)\n", status,
		    reason == nullptr ? "no runtime diagnostic" : reason);
	}
	assert(status == CUBLAS_STATUS_SUCCESS);
	assert(info == solved);
	int result = untouched_info;
	download(result, device_info, stream);
	receive(out.data(), c, out.size(), stream);
	if (fake) {
		assert(result == untouched_info);
		for (size_t i = 0; i < out.size(); i++)
			expect(out[i], value(initial.c[i]));
	} else if (deficient) {
		assert(result == rank_deficient_second);
	} else {
		assert(result == solved);
		check_solution(out, 0);
	}
	if (fake)
		expect_closed_stream_failure(handle, stream, solve);
	const void *allocations[] = {device_info, c_array, a_array, c, a};
	for (const void *ptr : allocations)
		assert(cudaFree(const_cast<void *>(ptr)) == cudaSuccess);
}

static void
run_device(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	run_device_case(handle, stream, fake, false);
	if (!fake)
		run_device_case(handle, stream, false, true);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, run_device);
}
#endif
