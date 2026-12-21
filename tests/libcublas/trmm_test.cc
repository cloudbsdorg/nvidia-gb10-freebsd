// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>

#include "invalid_blas_enum.h"
#include "solver_numeric_fixture.h"
#ifdef TRMM_TEST_DEVICE
#include <dlfcn.h>
#include "solver_device_fixture.h"
#endif

constexpr auto trmm = TRMM_ENTRY;
constexpr int rows = 2, cols = 3, a_ld = cols + 1, b_ld = rows + 1;
constexpr int separate_ld = b_ld + 1;
constexpr double nan_value = std::numeric_limits<double>::quiet_NaN();
using Triangular = std::array<Element, a_ld * cols>;
using Input = std::array<Element, b_ld * cols>;
using Output = std::array<Element, separate_ld * cols>;

struct Form {
	cublasSideMode_t side;
	cublasFillMode_t fill;
	cublasOperation_t trans;
	cublasDiagType_t diag;
	bool in_place;
	bool zero_scale;
};

constexpr Form validation_form = {CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_UPPER,
	CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, false, false};

constexpr Form forms[] = {
	{CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_N,
	    CUBLAS_DIAG_NON_UNIT, true, false},
	{CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_T,
	    CUBLAS_DIAG_UNIT, true, false},
	{CUBLAS_SIDE_RIGHT, CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_N,
	    CUBLAS_DIAG_NON_UNIT, true, false},
	{CUBLAS_SIDE_RIGHT, CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_C,
	    CUBLAS_DIAG_UNIT, true, false},
	{CUBLAS_SIDE_RIGHT, CUBLAS_FILL_MODE_LOWER, CUBLAS_OP_T,
	    CUBLAS_DIAG_NON_UNIT, false, false},
	{CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_N,
	    CUBLAS_DIAG_NON_UNIT, false, true},
};

struct MatrixCase {
	Triangular a;
	Input b;
	Output c;
	Element factor;
};

struct Request {
	cublasHandle_t handle;
	Form form;
	const Element *alpha, *a, *b;
	Element *c;
	int m = rows, n = cols, lda = a_ld, ldb = b_ld, ldc = separate_ld;

	cublasStatus_t run() const
	{
		return trmm(handle, form.side, form.fill, form.trans, form.diag,
		    m, n, alpha, a, lda, b, ldb, c, ldc);
	}
};

static bool
stored(cublasFillMode_t fill, int row, int col)
{
	return fill == CUBLAS_FILL_MODE_UPPER ? row <= col : row >= col;
}

static MatrixCase
make_case(Form form)
{
	MatrixCase data;
	data.a.fill(element(scalar(nan_value, nan_value)));
	data.b.fill(element(scalar(pad, -pad)));
	data.c.fill(element(scalar(pad, pad)));
	data.factor = element(form.zero_scale ? scalar(-0.0) : scalar(2, -1));
	const int order = form.side == CUBLAS_SIDE_LEFT ? rows : cols;
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	constexpr double double_precision_term = 0x1p-40;
#else
	constexpr double double_precision_term = 0;
#endif

	for (int col = 0; col < order; col++)
		for (int row = 0; row < order; row++)
			if (stored(form.fill, row, col) &&
			    (row != col || form.diag != CUBLAS_DIAG_UNIT))
				data.a[column_index(row, col, a_ld)] =
				    element(scalar(1 + row + col + double_precision_term,
				        row - 2 * col));
	for (int col = 0; col < cols; col++)
		for (int row = 0; row < rows; row++)
			data.b[column_index(row, col, b_ld)] =
			    element(scalar(2 * row - col, row + col - 1));
	if (form.in_place)
		std::copy(data.b.begin(), data.b.end(), data.c.begin());
	return data;
}

static Request
request_for(cublasHandle_t handle, Form form, const MatrixCase &data, Element *out)
{
	return Request{
	    .handle = handle, .form = form, .alpha = &data.factor,
	    .a = form.zero_scale ? nullptr : data.a.data(),
	    .b = form.zero_scale ? nullptr : form.in_place ? out : data.b.data(),
	    .c = out, .ldc = form.in_place ? b_ld : separate_ld
	};
}

static Scalar
reference_a(const MatrixCase &data, Form form, int row, int col)
{
	if (row == col && form.diag == CUBLAS_DIAG_UNIT)
		return scalar(1);
	if (form.trans != CUBLAS_OP_N)
		std::swap(row, col);
	if (!stored(form.fill, row, col))
		return {};
	return op_value(value(data.a[column_index(row, col, a_ld)]), form.trans);
}

static Scalar
reference(const MatrixCase &data, Form form, int row, int col)
{
	if (form.zero_scale)
		return {};
	Scalar sum{};
	if (form.side == CUBLAS_SIDE_LEFT) {
		for (int k = 0; k < rows; k++)
			sum += reference_a(data, form, row, k) *
			    value(data.b[column_index(k, col, b_ld)]);
	} else {
		for (int k = 0; k < cols; k++)
			sum += value(data.b[column_index(row, k, b_ld)]) *
			    reference_a(data, form, k, col);
	}
	return value(data.factor) * sum;
}

static void
check_result(const MatrixCase &before, const Output &after, const Request &request)
{
	for (int col = 0; col < request.n; col++)
		for (int row = 0; row < request.ldc; row++) {
			const int at = column_index(row, col, request.ldc);
			if (row < rows)
				expect(after[at], reference(before, request.form, row, col));
			else
				assert(std::memcmp(&after[at], &before.c[at], sizeof(Element)) == 0);
		}
}

template<typename Field, typename T>
static void
expect_rejection(const Request &valid, Field Request::*field, T bad)
{
	Request request = valid;
	request.*field = bad;
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
}

template<typename Field>
static void
reject_form(const Request &valid, Field Form::*field, Field bad)
{
	Request request = valid;
	request.form.*field = bad;
	assert(request.run() == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_validation(const Request &valid)
{
	Request missing = valid;
	missing.handle = nullptr;
	assert(missing.run() == CUBLAS_STATUS_NOT_INITIALIZED);

	const cublas_enum_test_args enums = {
	    .handle = valid.handle, .m = valid.m, .n = valid.n,
	    .alpha = valid.alpha, .a = valid.a, .b = valid.b, .c = valid.c,
	    .lda = valid.lda, .ldb = valid.ldb, .ldc = valid.ldc
	};
	assert(test_trmm_invalid_enums(&enums));
	reject_form(valid, &Form::fill, CUBLAS_FILL_MODE_FULL);
	reject_form(valid, &Form::trans, CUBLAS_OP_CONJG);
	for (int Request::*field : {&Request::m, &Request::n})
		expect_rejection(valid, field, -1);
	for (int Request::*field : {&Request::lda, &Request::ldb, &Request::ldc})
		expect_rejection(valid, field, rows - 1);

	constexpr uintptr_t end = std::numeric_limits<uintptr_t>::max();
	for (const Element *Request::*field : {&Request::alpha, &Request::a, &Request::b}) {
		expect_rejection(valid, field, nullptr);
		expect_rejection(valid, field, reinterpret_cast<const Element *>(end));
	}
	expect_rejection(valid, &Request::c, nullptr);
	expect_rejection(valid, &Request::c, reinterpret_cast<Element *>(end));
	expect_rejection(valid, &Request::a, valid.c);
	expect_rejection(valid, &Request::a, valid.b);
	expect_rejection(valid, &Request::b, valid.c + 1);
	expect_rejection(valid, &Request::b, valid.c);
	Request right = valid;
	right.form.side = CUBLAS_SIDE_RIGHT;
	expect_rejection(right, &Request::lda, cols - 1);
}

static void
check_empty(const Request &valid)
{
	Request empty = valid;
	empty.m = 0;
	empty.lda = empty.ldb = empty.ldc = 1;
	empty.a = empty.b = empty.c = nullptr;
	assert(empty.run() == CUBLAS_STATUS_SUCCESS);
	empty = valid;
	empty.n = 0;
	empty.a = empty.b = empty.c = nullptr;
	assert(empty.run() == CUBLAS_STATUS_SUCCESS);
}

#ifdef TRMM_TEST_DEVICE
static const void *observed_kernel;

extern "C" cudaError_t
cudaLaunchKernel(const void *function, dim3 grid, dim3 block, void **args,
    size_t shared, cudaStream_t stream)
{
	using Launch = decltype(&cudaLaunchKernel);
	static const auto launch = reinterpret_cast<Launch>(
	    dlsym(RTLD_NEXT, "cudaLaunchKernel"));

	assert(launch != nullptr);
	observed_kernel = function;
	return launch(function, grid, block, args, shared, stream);
}

struct KernelPaths {
	const void *in_place = nullptr;
	const void *separate = nullptr;

	void
	check(bool alias)
	{
		const void *&expected = alias ? in_place : separate;
		assert(observed_kernel != nullptr);
		if (expected == nullptr)
			expected = observed_kernel;
		assert(expected == observed_kernel);
		assert(in_place != separate);
	}
};

static void
run_device_case(cublasHandle_t handle, cudaStream_t stream, bool fake,
    cublasPointerMode_t mode, Form form, bool check_errors, KernelPaths &kernels)
{
	const MatrixCase before = make_case(form);
	Element *output = upload(before.c.data(), before.c.size(), stream);
	Element *input = upload(before.b.data(), before.b.size(), stream);
	Element *triangle = upload(before.a.data(), before.a.size(), stream);
	Element *factor = upload(before.factor, stream);
	Request request = request_for(handle, form, before, output);

	if (!form.zero_scale) {
		request.a = triangle;
		if (!form.in_place)
			request.b = input;
	}
	if (mode == CUBLAS_POINTER_MODE_DEVICE)
		request.alpha = factor;

	observed_kernel = nullptr;
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	kernels.check(form.in_place);
	Output after;
	receive(after.data(), output, after.size(), stream);
	if (fake)
		assert(std::memcmp(after.data(), before.c.data(), sizeof(after)) == 0);
	else
		check_result(before, after, request);

	if (check_errors && mode == CUBLAS_POINTER_MODE_HOST) {
		check_validation(request);
		check_empty(request);
		if (fake)
			expect_closed_stream_failure(handle, stream, [&] { return request.run(); });
	}
	if (check_errors && mode == CUBLAS_POINTER_MODE_DEVICE) {
		expect_rejection(request, &Request::alpha, output);
		expect_rejection(request, &Request::a, nullptr);
		expect_rejection(request, &Request::b, nullptr);
		if (fake) {
			Request absent = request;
			absent.a = nullptr;
			expect_closed_stream_failure(handle, stream, [&] { return absent.run(); });
		}
	}
	assert(cudaFree(factor) == cudaSuccess);
	assert(cudaFree(triangle) == cudaSuccess);
	assert(cudaFree(input) == cudaSuccess);
	assert(cudaFree(output) == cudaSuccess);
}

constexpr cublasPointerMode_t pointer_modes[] = {
	CUBLAS_POINTER_MODE_HOST, CUBLAS_POINTER_MODE_DEVICE
};

static void
run_device(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	KernelPaths kernels;

	for (const auto mode : pointer_modes) {
		assert(cublasSetPointerMode(handle, mode) == CUBLAS_STATUS_SUCCESS);
		run_device_case(handle, stream, fake, mode, validation_form, true, kernels);
		for (const Form &form : forms)
			run_device_case(handle, stream, fake, mode, form, false, kernels);
	}
}

int
main(int argc, char **argv)
{
	if (argc == 2 && std::strcmp(argv[1], "--launch-count") == 0) {
		std::printf("%zu\n", (std::size(forms) + 1) * std::size(pointer_modes));
		return (0);
	}
	return run_solver_device_fixture(argc, argv, run_device);
}
#else
static void
check_single_column_alias(cublasHandle_t handle)
{
	constexpr Form form = {CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_LOWER,
	    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, true, false};
	const MatrixCase before = make_case(form);
	Output after = before.c;
	Request request = request_for(handle, form, before, after.data());

	/* For one column, the two leading dimensions describe the same view. */
	request.n = 1;
	request.ldc = separate_ld;
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	check_result(before, after, request);
}

static void
check_unavailable(cublasHandle_t handle)
{
	const MatrixCase before = make_case(validation_form);
	Output after = before.c;
	const Request request = request_for(handle, validation_form, before, after.data());
	assert(request.run() == CUBLAS_STATUS_NOT_SUPPORTED);
	assert(std::memcmp(before.c.data(), after.data(), sizeof(after)) == 0);
}

static void
check_host_case(cublasHandle_t handle, Form form, bool check_errors)
{
	const MatrixCase before = make_case(form);
	Output after = before.c;
	const Request request = request_for(handle, form, before, after.data());

	if (check_errors) {
		check_validation(request);
		check_empty(request);
	}
	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	check_result(before, after, request);
}

int
main(int argc, char **argv)
{
	cublasHandle_t handle;
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		check_unavailable(handle);
		assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
		return 0;
	}
	check_host_case(handle, validation_form, true);
	for (const Form &form : forms)
		check_host_case(handle, form, false);

	check_single_column_alias(handle);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	check_unavailable(handle);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
#endif
