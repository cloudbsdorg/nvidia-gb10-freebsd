// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <climits>
#include <cstring>

#include "solver_numeric_fixture.h"
#ifdef GEMM3M_TEST_DEVICE
#include "solver_device_fixture.h"
#endif

#if defined(TEST_COMPLEX_DOUBLE)
constexpr auto gemm3m = cublasZgemm3m;
[[maybe_unused]] constexpr auto ordinary = cublasZgemm;
#else
constexpr auto gemm3m = cublasCgemm3m;
[[maybe_unused]] constexpr auto ordinary = cublasCgemm;
#endif

using Real = decltype(Element{}.x);
using Gemm = decltype(gemm3m);

constexpr int rows = 2, columns = 3, inner = 2;
constexpr int a_ld = inner + 2, b_ld = columns + 1, c_ld = rows + 1;
constexpr Real tiny = std::numeric_limits<Real>::epsilon() / 4;

using AMatrix = std::array<Element, a_ld * rows>;
using BMatrix = std::array<Element, b_ld * inner>;
using CMatrix = std::array<Element, c_ld * columns>;

struct Request {
	cublasHandle_t handle;
	const Element *alpha, *beta, *a, *b;
	Element *c;
	int m = rows, n = columns, k = inner;
	int lda = a_ld, ldb = b_ld, ldc = c_ld;
	cublasOperation_t op_a = CUBLAS_OP_T, op_b = CUBLAS_OP_C;

	cublasStatus_t run(Gemm routine = gemm3m) const
	{
		return (routine(handle, op_a, op_b, m, n, k, alpha, a, lda,
		    b, ldb, beta, c, ldc));
	}
};

struct Matrices {
	AMatrix a;
	BMatrix b;
	CMatrix c;
	Element alpha, beta;
};

static Matrices
make_matrices()
{
	Matrices data;
	data.a.fill(element(scalar(pad)));
	data.b.fill(element(scalar(pad)));
	data.c.fill(element(scalar(pad)));
	data.alpha = element(scalar(2, -1));
	data.beta = element(scalar(-1, 1));
	for (int idx = 0; idx < inner; idx++) {
		for (int row = 0; row < rows; row++)
			data.a[column_index(idx, row, a_ld)] =
			    element(scalar(idx + row + 1, idx - row + 1));
		for (int col = 0; col < columns; col++)
			data.b[column_index(col, idx, b_ld)] =
			    element(scalar(col - idx + 1, col + idx + 1));
	}
	for (int col = 0; col < columns; col++)
		for (int row = 0; row < rows; row++)
			data.c[column_index(row, col, c_ld)] =
			    element(scalar(row - col, row + col + 1));
	return (data);
}

static Scalar
reference_sum(const Matrices &data, const Request &job, int row, int col)
{
	Scalar sum{};

	for (int idx = 0; idx < job.k; idx++) {
		const Scalar a = value(data.a[column_index(idx, row, a_ld)]);
		const Scalar b = value(data.b[column_index(col, idx, b_ld)]);

		sum += op_value(a, job.op_a) * op_value(b, job.op_b);
	}
	return (sum);
}

static void
check_matrix(const Matrices &data, const Request &job, const CMatrix &out)
{
	const Scalar alpha = value(data.alpha), beta = value(data.beta);

	for (int col = 0; col < columns; col++) {
		for (int row = 0; row < rows; row++) {
			const int at = column_index(row, col, c_ld);
			const Scalar saved = beta == Scalar{} ? Scalar{} : value(data.c[at]);

			expect(out[at], alpha * reference_sum(data, job, row, col) +
			    beta * saved);
		}
		expect(out[column_index(rows, col, c_ld)], scalar(pad));
	}
}

struct Witness {
	Element input = element(scalar(1, tiny));
	Element alpha = element(scalar(1));
	Element beta = element(scalar(0));
	Element initial = element(scalar(-1, 1));

	static Request job(cublasHandle_t handle, const Element *alpha,
	    const Element *beta, const Element *input, Element *output)
	{
		return Request{handle, alpha, beta, input, input, output, 1, 1, 1,
		    1, 1, 1, CUBLAS_OP_N, CUBLAS_OP_N};
	}
};

static void
check_gauss_witness(Element out)
{
	// Both sums of components round to 1. The three products are
	// 1, tiny squared, and 1, respectively, before reconstruction.
	assert(out.x == 1 && out.y == -(tiny * tiny));
}

#ifndef GEMM3M_TEST_DEVICE
static void
check_invalid(const Request &valid)
{
	Request job = valid;
	job.handle = nullptr;
	assert(job.run() == CUBLAS_STATUS_NOT_INITIALIZED);
	for (auto field : {&Request::op_a, &Request::op_b}) {
		job = valid;
		job.*field = CUBLAS_OP_CONJG;
		assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);
	}
	for (auto field : {&Request::m, &Request::n, &Request::k}) {
		job = valid;
		job.*field = -1;
		assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);
	}
	for (auto field : {&Request::lda, &Request::ldb, &Request::ldc}) {
		job = valid;
		job.*field = 1;
		assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);
	}
	for (auto field : {&Request::a, &Request::b, &Request::alpha, &Request::beta}) {
		job = valid;
		job.*field = nullptr;
		assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);
	}
	job = valid;
	job.c = nullptr;
	assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);

	job = valid;
	job.m = job.k = job.lda = job.ldb = job.ldc = INT_MAX;
	assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_special_cases(Matrices data, Request job, CMatrix &out)
{
	job.k = 0;
	job.a = job.b = nullptr;
	assert(job.run() == CUBLAS_STATUS_SUCCESS);
	check_matrix(data, job, out);

	job.c = nullptr;
	job.m = 0;
	assert(job.run() == CUBLAS_STATUS_SUCCESS);
	job.m = rows;
	job.n = 0;
	assert(job.run() == CUBLAS_STATUS_SUCCESS);

	out = data.c;
	const double nan = std::numeric_limits<double>::quiet_NaN();
	for (int col = 0; col < columns; col++)
		for (int row = 0; row < rows; row++)
			out[column_index(row, col, c_ld)] = element(scalar(nan, nan));
	data.beta = element(scalar(0));
	job = {job.handle, &data.alpha, &data.beta, data.a.data(), data.b.data(),
	    out.data()};
	assert(job.run() == CUBLAS_STATUS_SUCCESS);
	check_matrix(data, job, out);
}

static void
check_witness(cublasHandle_t handle)
{
	const Witness input;
	Element result = input.initial;
	const Request job = Witness::job(handle, &input.alpha, &input.beta,
	    &input.input, &result);

	assert(job.run() == CUBLAS_STATUS_SUCCESS);
	check_gauss_witness(result);
	assert(job.run(ordinary) == CUBLAS_STATUS_SUCCESS);
	assert(result.x == 1 && result.y == tiny + tiny);
}

int
main()
{
	const Matrices data = make_matrices();
	CMatrix out = data.c;
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	Request job{handle, &data.alpha, &data.beta, data.a.data(), data.b.data(),
	    out.data()};
	check_invalid(job);
	assert(std::memcmp(data.c.data(), out.data(), sizeof(out)) == 0);
	assert(job.run() == CUBLAS_STATUS_SUCCESS);
	check_matrix(data, job, out);

	out = data.c;
	job.op_a = CUBLAS_OP_C;
	job.op_b = CUBLAS_OP_T;
	assert(job.run() == CUBLAS_STATUS_SUCCESS);
	check_matrix(data, job, out);
	out = data.c;
	check_special_cases(data, job, out);
	check_witness(handle);

	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(job.run() == CUBLAS_STATUS_NOT_SUPPORTED);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
#else
static void
check_device_witness(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const Witness input;
	Element result;
	Element *a = upload(input.input, stream);
	Element *c = upload(input.initial, stream);
	const Request job = Witness::job(handle, &input.alpha, &input.beta, a, c);

	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(job.run() == CUBLAS_STATUS_SUCCESS);
	receive(result, c, stream);
	if (fake)
		assert(value(result) == value(input.initial));
	else
		check_gauss_witness(result);
	assert(cudaFree(c) == cudaSuccess);
	assert(cudaFree(a) == cudaSuccess);
}

static void
check_device_modes(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const Matrices data = make_matrices();
	Element *a = upload(data.a.data(), data.a.size(), stream);
	Element *b = upload(data.b.data(), data.b.size(), stream);
	Element *c = upload(data.c.data(), data.c.size(), stream);
	Element *alpha = upload(data.alpha, stream);
	Element *beta = upload(data.beta, stream);
	Request job{handle, &data.alpha, &data.beta, a, b, c};
	CMatrix out;

	for (auto mode : {CUBLAS_POINTER_MODE_HOST, CUBLAS_POINTER_MODE_DEVICE}) {
		assert(cublasSetPointerMode(handle, mode) == CUBLAS_STATUS_SUCCESS);
		job.alpha = mode == CUBLAS_POINTER_MODE_HOST ? &data.alpha : alpha;
		job.beta = mode == CUBLAS_POINTER_MODE_HOST ? &data.beta : beta;
		assert(cudaMemcpyAsync(c, data.c.data(), sizeof(data.c),
		    cudaMemcpyHostToDevice, stream) == cudaSuccess);
		assert(job.run() == CUBLAS_STATUS_SUCCESS);
		receive(out.data(), c, out.size(), stream);
		if (fake)
			assert(std::memcmp(out.data(), data.c.data(), sizeof(out)) == 0);
		else
			check_matrix(data, job, out);
	}
	if (fake) {
		expect_closed_stream_failure(handle, stream, [&] { return job.run(); });
		(void)cudaGetLastError();
	}
	for (void *allocation : {beta, alpha, c, b, a})
		assert(cudaFree(allocation) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return (run_solver_device_fixture(argc, argv, CUBLAS_POINTER_MODE_HOST,
	    {check_device_modes, check_device_witness}));
}
#endif
