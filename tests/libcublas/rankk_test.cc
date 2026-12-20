// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>

#include "solver_numeric_fixture.h"
#ifdef RANKK_TEST_DEVICE
#include "solver_device_fixture.h"
#endif

#if defined(TEST_HERMITIAN) && defined(TEST_COMPLEX)
using Scale = float;
#elif defined(TEST_HERMITIAN) && defined(TEST_COMPLEX_DOUBLE)
using Scale = double;
#else
using Scale = Element;
#endif

#ifdef TEST_HERMITIAN
constexpr bool hermitian = true;
constexpr cublasOperation_t transpose_op = CUBLAS_OP_C;
#else
constexpr bool hermitian = false;
constexpr cublasOperation_t transpose_op = CUBLAS_OP_T;
#endif

constexpr auto rankk = RANKK_ENTRY;
/* Keep the stored non-transposed and transposed leading dimensions distinct. */
constexpr int order = 3, inner = 2, a_n_ld = order + 2, a_t_ld = inner + 2;
constexpr int c_ld = order + 2;
constexpr double nan_value = std::numeric_limits<double>::quiet_NaN();
using Input = std::array<Element, a_t_ld * order>;
using Output = std::array<Element, c_ld * order>;

struct Scales {
	Scale alpha, alpha_guard, beta, beta_guard;
};

struct MatrixCase {
	Input a;
	Output c;
	Scales scales;
};

struct Request {
	cublasHandle_t handle;
	const Scale *alpha, *beta;
	const Element *a;
	Element *c;
	cublasFillMode_t fill;
	cublasOperation_t trans;
	int n = order, k = inner, lda = a_n_ld, ldc = c_ld;

	cublasStatus_t run() const
	{
		return rankk(handle, fill, trans, n, k, alpha, a, lda, beta, c, ldc);
	}
};

static Scale
scale(double real, [[maybe_unused]] double imaginary = 0)
{
#ifdef TEST_HERMITIAN
	return static_cast<Scale>(real);
#else
	return element(scalar(real, imaginary));
#endif
}

static Scalar
scale_value(Scale stored)
{
#ifdef TEST_HERMITIAN
	return {stored, 0};
#else
	return value(stored);
#endif
}

static int
input_at(cublasOperation_t trans, int row, int p)
{
	return trans == CUBLAS_OP_N ? column_index(row, p, a_n_ld) :
	    column_index(p, row, a_t_ld);
}

static MatrixCase
make_case(cublasOperation_t trans)
{
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	constexpr double fine = 0x1p-40;
#else
	constexpr double fine = 0;
#endif
	MatrixCase data;
	data.a.fill(element(scalar(pad)));
	data.c.fill(element(scalar(pad, -pad)));
	data.scales = {scale(2, 1), scale(11, -3), scale(-1, 2), scale(-9, 5)};
	for (int p = 0; p < inner; p++)
		for (int row = 0; row < order; row++)
			data.a[input_at(trans, row, p)] =
			    element(scalar(1 + row - p + fine, 2 + row + p));
	for (int col = 0; col < order; col++)
		for (int row = 0; row < order; row++)
			data.c[column_index(row, col, c_ld)] = element(scalar(
			    row + col - 2, hermitian && row == col ? nan_value : row - col));
	return data;
}

static Request
request_for(cublasHandle_t handle, const MatrixCase &before, Element *c,
    cublasFillMode_t fill, cublasOperation_t trans)
{
	return Request{
	    .handle = handle, .alpha = &before.scales.alpha, .beta = &before.scales.beta,
	    .a = before.a.data(), .c = c, .fill = fill, .trans = trans,
	    .lda = trans == CUBLAS_OP_N ? a_n_ld : a_t_ld
	};
}

static bool
stored(cublasFillMode_t fill, int row, int col)
{
	return fill == CUBLAS_FILL_MODE_UPPER ? row <= col : row >= col;
}

static Scalar
reference_cell(const MatrixCase &before, const Request &request, int row, int col)
{
	const Scalar alpha = scale_value(before.scales.alpha);
	const Scalar beta = scale_value(before.scales.beta);
	Scalar sum{};
	if (alpha != Scalar{})
		for (int p = 0; p < request.k; p++) {
			const Scalar left = op_value(value(before.a[input_at(request.trans,
			    row, p)]), request.trans);
			Scalar right = op_value(value(before.a[input_at(request.trans,
			    col, p)]), request.trans);
			if (hermitian)
				right = std::conj(right);
			sum += left * right;
		}

	Scalar result = alpha * sum;
	if (beta != Scalar{}) {
		Scalar old = value(before.c[column_index(row, col, c_ld)]);
		if (hermitian && row == col)
			old.imag(0);
		result += beta * old;
	}
	if (hermitian && row == col)
		result.imag(0);
	return result;
}

static void
check_cells(const MatrixCase &before, const Output &actual, const Request &request)
{
	for (int col = 0; col < order; col++)
		for (int row = 0; row < c_ld; row++) {
			const int at = column_index(row, col, c_ld);
			if (row >= order || !stored(request.fill, row, col)) {
				assert(std::memcmp(&actual[at], &before.c[at], sizeof(Element)) == 0);
				continue;
			}
			expect(actual[at], reference_cell(before, request, row, col));
			if (hermitian && row == col)
				assert(!std::signbit(value(actual[at]).imag()));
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

static void
check_validation(const Request &valid)
{
	Request missing_handle = valid;
	missing_handle.handle = nullptr;
	assert(missing_handle.run() == CUBLAS_STATUS_NOT_INITIALIZED);

	for (int Request::*dimension : {&Request::n, &Request::k, &Request::lda, &Request::ldc})
		expect_rejection(valid, dimension, -1);

	constexpr uintptr_t end = std::numeric_limits<uintptr_t>::max();
	for (const Scale *Request::*operand : {&Request::alpha, &Request::beta}) {
		expect_rejection(valid, operand, nullptr);
		expect_rejection(valid, operand, reinterpret_cast<const Scale *>(end));
	}
	expect_rejection(valid, &Request::fill, CUBLAS_FILL_MODE_FULL);
	expect_rejection(valid, &Request::trans, CUBLAS_OP_CONJG);
#if defined(TEST_HERMITIAN)
	expect_rejection(valid, &Request::trans, CUBLAS_OP_T);
#elif defined(TEST_COMPLEX) || defined(TEST_COMPLEX_DOUBLE)
	expect_rejection(valid, &Request::trans, CUBLAS_OP_C);
#endif
	expect_rejection(valid, &Request::lda, order - 1);
	expect_rejection(valid, &Request::ldc, order - 1);
	expect_rejection(valid, &Request::a, nullptr);
	expect_rejection(valid, &Request::a, valid.c + 1);
	expect_rejection(valid, &Request::a, reinterpret_cast<const Element *>(end));
	expect_rejection(valid, &Request::c, nullptr);
	expect_rejection(valid, &Request::c, reinterpret_cast<Element *>(end));

	Request transposed = valid;
	transposed.trans = transpose_op;
	expect_rejection(transposed, &Request::lda, inner - 1);

	Request empty = valid;
	empty.n = 0;
	empty.lda = empty.ldc = 1;
	empty.a = empty.c = nullptr;
	assert(empty.run() == CUBLAS_STATUS_SUCCESS);
}

enum class Form { normal, transpose, conjugate_transpose, beta_zero, alpha_zero, inner_zero };

static Request
select_case(cublasHandle_t handle, MatrixCase &before, Element *out, Form form)
{
	cublasOperation_t trans = CUBLAS_OP_N;

	if (form == Form::transpose)
		trans = transpose_op;
	if (form == Form::conjugate_transpose)
		trans = CUBLAS_OP_C;
	const cublasFillMode_t fill = trans == CUBLAS_OP_N ?
	    CUBLAS_FILL_MODE_UPPER : CUBLAS_FILL_MODE_LOWER;
	before = make_case(trans);
	Request request = request_for(handle, before, out, fill, trans);
	if (form == Form::beta_zero) {
		before.scales.beta = scale(0);
		before.c.fill(element(scalar(nan_value, nan_value)));
	}
	if (form == Form::alpha_zero) {
		before.scales.alpha = scale(-0.0);
		request.a = nullptr;
	}
	if (form == Form::inner_zero) {
		request.k = 0;
		request.a = nullptr;
	}
	return request;
}

constexpr Form forms[] = {
	Form::normal, Form::transpose,
#if defined(TEST_FLOAT) || defined(TEST_DOUBLE)
	Form::conjugate_transpose,
#endif
	Form::beta_zero, Form::alpha_zero, Form::inner_zero
};

#ifdef RANKK_TEST_DEVICE
static void
exercise_device_form(cublasHandle_t handle, cudaStream_t stream, bool fake,
    cublasPointerMode_t mode, Form form)
{
	MatrixCase before;
	Output after{};
	Request request = select_case(handle, before, after.data(), form);
	Element *device_out = upload(before.c.data(), before.c.size(), stream);
	Element *device_a = upload(before.a.data(), before.a.size(), stream);
	Scales *device_scales = upload(before.scales, stream);
	request.c = device_out;
	if (request.a != nullptr)
		request.a = device_a;
	if (mode == CUBLAS_POINTER_MODE_DEVICE) {
		request.alpha = &device_scales->alpha;
		request.beta = &device_scales->beta;
		if (form == Form::normal) {
			const auto alias = reinterpret_cast<const Scale *>(device_out);
			expect_rejection(request, &Request::alpha, alias);
			expect_rejection(request, &Request::beta, alias);
			expect_rejection(request, &Request::a, nullptr);
			expect_rejection(request, &Request::a, request.c + 1);
		}
	}

	assert(request.run() == CUBLAS_STATUS_SUCCESS);
	receive(after.data(), device_out, after.size(), stream);
	if (fake)
		assert(std::memcmp(after.data(), before.c.data(), sizeof(after)) == 0);
	else
		check_cells(before, after, request);

	if (mode == CUBLAS_POINTER_MODE_HOST && form == Form::normal) {
		check_validation(request);
		if (fake)
			expect_closed_stream_failure(handle, stream, [&] { return request.run(); });
	}

	assert(cudaFree(device_scales) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
	assert(cudaFree(device_out) == cudaSuccess);
}

constexpr cublasPointerMode_t pointer_modes[] = {
	CUBLAS_POINTER_MODE_HOST, CUBLAS_POINTER_MODE_DEVICE
};

static void
run_device(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	for (const auto mode : pointer_modes) {
		assert(cublasSetPointerMode(handle, mode) == CUBLAS_STATUS_SUCCESS);
		for (const Form form : forms)
			exercise_device_form(handle, stream, fake, mode, form);
	}
}

int
main(int argc, char **argv)
{
	if (argc == 2 && std::strcmp(argv[1], "--launch-count") == 0) {
		std::printf("%zu\n", std::size(forms) * std::size(pointer_modes));
		return (0);
	}
	return run_solver_device_fixture(argc, argv, run_device);
}
#else
int
main()
{
	cublasHandle_t handle;
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	for (const Form form : forms) {
		MatrixCase before;
		Output after;
		const Request request = select_case(handle, before, after.data(), form);
		after = before.c;
		if (form == Form::normal)
			check_validation(request);
		assert(request.run() == CUBLAS_STATUS_SUCCESS);
		check_cells(before, after, request);
	}
	const MatrixCase before = make_case(CUBLAS_OP_N);
	Output after = before.c;
	const Request request = request_for(handle, before, after.data(),
	    CUBLAS_FILL_MODE_UPPER, CUBLAS_OP_N);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(request.run() == CUBLAS_STATUS_NOT_SUPPORTED);
	assert(std::memcmp(before.c.data(), after.data(), sizeof(after)) == 0);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
#endif
