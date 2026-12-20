// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cstddef>
#include <cstring>

#include "solver_numeric_fixture.h"

#ifdef TEST_DEVICE
#include <cuda_runtime_api.h>
#endif

#if defined(TEST_DOUBLE)
constexpr auto gemv_pointers = cublasDgemvBatched;
constexpr auto gemv_strided = cublasDgemvStridedBatched;
constexpr double perturbation = 0x1p-40;
#elif defined(TEST_COMPLEX)
constexpr auto gemv_pointers = cublasCgemvBatched;
constexpr auto gemv_strided = cublasCgemvStridedBatched;
constexpr double perturbation = 0.0;
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto gemv_pointers = cublasZgemvBatched;
constexpr auto gemv_strided = cublasZgemvStridedBatched;
constexpr double perturbation = 0x1p-40;
#endif

enum class Form { pointers, strided };
constexpr int rows = 2, cols = 3, lda = rows + 1;
constexpr int gap = 2;
constexpr int a_stride = lda * cols + 1;
constexpr int x_stride = rows * gap + 1;
constexpr int y_stride = cols * gap + 1;

struct Buffers {
	std::array<Element, members * a_stride> a{};
	std::array<Element, members * x_stride> x{};
	std::array<Element, members * y_stride> y{};
};

struct Call {
	cublasHandle_t h;
	cublasOperation_t op = CUBLAS_OP_C;
	int m = rows, n = cols, ld = lda, incx = -gap, incy = gap;
	int count = members;
	long long sa = a_stride, sx = x_stride, sy = y_stride;
	const Element *alpha, *beta;
	const Element *a, *x;
	Element *y;
	const Element *const *a_table;
	const Element *const *x_table;
	Element *const *y_table;

	cublasStatus_t invoke(Form form) const;
};

cublasStatus_t
Call::invoke(Form form) const
{
	if (form == Form::pointers)
		return gemv_pointers(h, op, m, n, alpha, a_table, ld, x_table,
		    incx, beta, y_table, incy, count);
	return gemv_strided(h, op, m, n, alpha, a, ld, sa, x, incx, sx,
	    beta, y, incy, sy, count);
}

static Buffers
input()
{
	Buffers b;

	b.a.fill(element(scalar(pad)));
	b.x.fill(element(scalar(pad)));
	b.y.fill(element(scalar(pad)));
	for (int member = 0; member < members; member++) {
		for (int c = 0; c < cols; c++)
			for (int r = 0; r < rows; r++)
				b.a[member * a_stride + column_index(r, c, lda)] =
				    element(scalar(member + r + c + 1 +
				    perturbation, r - c));
		for (int r = 0; r < rows; r++)
			b.x[member * x_stride + r * gap] =
			    element(scalar(member + r + 1, r - member));
	}
	return b;
}

static void
check_output(const Buffers &before, const Element *actual, Form form,
    Scalar alpha, Scalar beta)
{
	for (int member = 0; member < members; member++) {
		const int a_member = form == Form::pointers ?
		    members - 1 - member : member;

		for (int i = 0; i < y_stride; i++) {
			const int at = member * y_stride + i;

			if (i % gap != 0 || i / gap >= cols) {
				expect(actual[at], value(before.y[at]));
				continue;
			}
			const int col = i / gap;
			Scalar sum{};
			for (int r = 0; r < rows; r++) {
				const int a = a_member * a_stride +
				    column_index(r, col, lda);
				const int x = member * x_stride + (rows - 1 - r) * gap;

				sum += std::conj(value(before.a[a])) * value(before.x[x]);
			}
			expect(actual[at], alpha * sum + beta * value(before.y[at]));
		}
	}
}

#ifndef TEST_DEVICE
static void
check_shape(Form form, const Call &args)
{
	Call bad = args;
	bad.h = nullptr;
	assert(bad.invoke(form) == CUBLAS_STATUS_NOT_INITIALIZED);
	bad = args;
	bad.op = CUBLAS_OP_CONJG;
	assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);

	for (int Call::*field : {&Call::m, &Call::n, &Call::count}) {
		bad = args;
		bad.*field = -1;
		assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
		bad.*field = 0;
		assert(bad.invoke(form) == CUBLAS_STATUS_SUCCESS);
	}
	for (int Call::*field : {&Call::ld, &Call::incx, &Call::incy}) {
		bad = args;
		bad.*field = 0;
		assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
	}

	constexpr int huge = std::numeric_limits<int>::max();
	constexpr int huge_inc = std::numeric_limits<int>::min();
	bad = args;
	bad.m = bad.n = bad.ld = huge;
	assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
#if defined(TEST_COMPLEX_DOUBLE)
	// The resulting matrix fits with eight-byte elements, but Z uses sixteen.
	constexpr int wide_only = huge / 2;
	bad.m = bad.n = bad.ld = wide_only;
	assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
#endif
	bad = args;
	bad.op = CUBLAS_OP_N;
	bad.m = bad.ld = 1;
	bad.n = huge;
	bad.incx = huge_inc;
	assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
	bad.m = bad.ld = huge;
	bad.n = bad.incx = 1;
	bad.incy = huge_inc;
	assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
}

static void
check_addresses(Form form, const Call &args)
{
	for (const Element *Call::*field : {&Call::alpha, &Call::beta}) {
		Call bad = args;
		bad.*field = nullptr;
		assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
	}
	if (form == Form::pointers) {
		Call bad = args;
		bad.a_table = nullptr;
		assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
		bad = args;
		bad.x_table = nullptr;
		assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
		bad = args;
		bad.y_table = nullptr;
		assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
		return;
	}

	for (const Element *Call::*field : {&Call::a, &Call::x}) {
		Call bad = args;
		bad.*field = nullptr;
		assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
	}
	Call bad = args;
	bad.y = nullptr;
	assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);

	for (long long Call::*field : {&Call::sa, &Call::sx, &Call::sy})
		for (long long stride : {0LL, std::numeric_limits<long long>::min(),
		    std::numeric_limits<long long>::max()}) {
			bad = args;
			bad.*field = stride;
			assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
		}
#if defined(TEST_COMPLEX_DOUBLE)
	// The final matrix cell extends beyond a representable byte offset.
	bad = args;
	bad.sa = std::numeric_limits<std::ptrdiff_t>::max() / sizeof(Element);
	assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
#endif
}

static void
check_late_null_members(const Call &call, Buffers &current, const Buffers &before)
{
	std::array<const Element *, members> a{}, x{};
	std::array<Element *, members> y{};
	for (int i = 0; i < members; i++) {
		a[i] = call.a_table[i];
		x[i] = call.x_table[i];
		y[i] = call.y_table[i];
	}
	Call bad = call;
	bad.a_table = a.data();
	bad.x_table = x.data();
	bad.y_table = y.data();
	for (auto *table : {&a, &x}) {
		const auto saved = table->back();

		table->back() = nullptr;
		assert(bad.invoke(Form::pointers) == CUBLAS_STATUS_INVALID_VALUE);
		assert(std::memcmp(current.y.data(), before.y.data(), sizeof(current.y)) == 0);
		table->back() = saved;
	}
	y.back() = nullptr;
	assert(bad.invoke(Form::pointers) == CUBLAS_STATUS_INVALID_VALUE);
	assert(std::memcmp(current.y.data(), before.y.data(), sizeof(current.y)) == 0);
}

static void
test_host(Form form, cublasHandle_t h)
{
	const Buffers before = input();
	Buffers b = before;
	const Element alpha = element(scalar(2.0, 1.0));
	const Element beta = element(scalar(1.0, -1.0));
	const Element *a[members] = {b.a.data() + a_stride, b.a.data()};
	const Element *x[members] = {b.x.data(), b.x.data() + x_stride};
	Element *y[members] = {b.y.data(), b.y.data() + y_stride};
	Call call{
	    .h = h, .alpha = &alpha, .beta = &beta, .a = b.a.data(), .x = b.x.data(),
	    .y = b.y.data(), .a_table = a, .x_table = x, .y_table = y
	};

	check_shape(form, call);
	check_addresses(form, call);
	if (form == Form::pointers)
		check_late_null_members(call, b, before);

	assert(cublasSetPointerMode(h, CUBLAS_POINTER_MODE_DEVICE) == CUBLAS_STATUS_SUCCESS);
	assert(call.invoke(form) == CUBLAS_STATUS_NOT_SUPPORTED);
	assert(cublasSetPointerMode(h, CUBLAS_POINTER_MODE_HOST) == CUBLAS_STATUS_SUCCESS);
	assert(std::memcmp(b.y.data(), before.y.data(), sizeof(b.y)) == 0);

	if (form == Form::strided) {
		call.a += a_stride;
		call.x += x_stride;
		call.y += y_stride;
		call.sa = -a_stride;
		call.sx = -x_stride;
		call.sy = -y_stride;
	}
	assert(call.invoke(form) == CUBLAS_STATUS_SUCCESS);
	check_output(before, b.y.data(), form, value(alpha), value(beta));
}
#else
template <typename T> static T *
upload(const T *host, size_t bytes, cudaStream_t stream)
{
	void *device;

	assert(cudaMalloc(&device, bytes) == cudaSuccess);
	assert(cudaMemcpyAsync(device, host, bytes, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return static_cast<T *>(device);
}

static void
check_closed_stream(Form form, const Call &call, cudaStream_t stream)
{
	cudaStream_t closed;

	assert(cudaStreamCreate(&closed) == cudaSuccess);
	assert(cudaStreamDestroy(closed) == cudaSuccess);
	assert(cublasSetStream(call.h, closed) == CUBLAS_STATUS_SUCCESS);
	assert(call.invoke(form) == CUBLAS_STATUS_EXECUTION_FAILED);
	(void)cudaGetLastError();
	assert(cublasSetStream(call.h, stream) == CUBLAS_STATUS_SUCCESS);
}

static void
test_device(Form form, cublasHandle_t h, cudaStream_t stream, bool fake)
{
	const Buffers b = input();
	const Element alpha = element(scalar(2.0, 1.0));
	const Element beta = element(scalar(1.0, -1.0));
	Element *da = upload(&alpha, sizeof(alpha), stream);
	Element *db = upload(&beta, sizeof(beta), stream);
	Element *dm = upload(b.a.data(), sizeof(b.a), stream);
	Element *dx = upload(b.x.data(), sizeof(b.x), stream);
	Element *dy = upload(b.y.data(), sizeof(b.y), stream);
	const Element *a[members] = {dm + a_stride, dm};
	const Element *x[members] = {dx, dx + x_stride};
	Element *y[members] = {dy, dy + y_stride};
	auto *at = upload(a, sizeof(a), stream);
	auto *xt = upload(x, sizeof(x), stream);
	auto *yt = upload(y, sizeof(y), stream);
	std::array<Element, members * y_stride> result{};
	const Call call{
	    .h = h, .alpha = da, .beta = db, .a = dm, .x = dx, .y = dy,
	    .a_table = at, .x_table = xt, .y_table = yt
	};

	Call bad = call;
	bad.beta = nullptr;
	assert(bad.invoke(form) == CUBLAS_STATUS_INVALID_VALUE);
	assert(call.invoke(form) == CUBLAS_STATUS_SUCCESS);
	if (fake)
		check_closed_stream(form, call, stream);
	assert(cudaMemcpyAsync(result.data(), dy, sizeof(result),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	if (fake)
		assert(std::memcmp(result.data(), b.y.data(), sizeof(result)) == 0);
	else
		check_output(b, result.data(), form, value(alpha), value(beta));
	for (void *p : {static_cast<void *>(at), static_cast<void *>(xt),
	    static_cast<void *>(yt), static_cast<void *>(da), static_cast<void *>(db),
	    static_cast<void *>(dm), static_cast<void *>(dx), static_cast<void *>(dy)})
		assert(cudaFree(p) == cudaSuccess);
}
#endif

int
main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	cublasHandle_t h;

	assert(cublasCreate(&h) == CUBLAS_STATUS_SUCCESS);
#ifdef TEST_DEVICE
	const bool fake = argc > 1 && std::strcmp(argv[1], "fake") == 0;
	cudaStream_t stream;

	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasSetStream(h, stream) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetPointerMode(h, CUBLAS_POINTER_MODE_DEVICE) == CUBLAS_STATUS_SUCCESS);
	test_device(Form::pointers, h, stream, fake);
	test_device(Form::strided, h, stream, fake);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
#else
	test_host(Form::pointers, h);
	test_host(Form::strided, h);
#endif
	assert(cublasDestroy(h) == CUBLAS_STATUS_SUCCESS);
}
