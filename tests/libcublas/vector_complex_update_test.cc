// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "solver_numeric_fixture.h"

#ifdef VECTOR_COMPLEX_DEVICE
#include <cuda_runtime_api.h>
#endif

#if defined(TEST_COMPLEX_DOUBLE)
constexpr auto axpy = cublasZaxpy;
constexpr auto copy = cublasZcopy;
constexpr auto scal = cublasZscal;
using Bits = uint64_t;
constexpr Bits quiet_nan = UINT64_C(0x7ff8000000000000);
constexpr Bits sign_bit = UINT64_C(0x8000000000000000);
constexpr double precision_bit = 0x1p-40;
#else
constexpr auto axpy = cublasCaxpy;
constexpr auto copy = cublasCcopy;
constexpr auto scal = cublasCscal;
using Bits = uint32_t;
constexpr Bits quiet_nan = UINT32_C(0x7fc00000);
constexpr Bits sign_bit = UINT32_C(0x80000000);
constexpr double precision_bit = 0.0;
#endif

constexpr int logical_size = 3, stride = 2;
constexpr int last = (logical_size - 1) * stride;
constexpr int storage = last + 1;
constexpr Bits payload = 0x53;
using Vector = std::array<Element, storage>;

enum class Operation { axpy, copy, scal };

struct Call {
	cublasHandle_t handle;
	Operation operation;
	const Element *x, *alpha;
	Element *y;
	int count = logical_size;
	int incx = -stride, incy = stride;

	cublasStatus_t invoke() const;
};

cublasStatus_t
Call::invoke() const
{
	if (operation == Operation::axpy)
		return axpy(handle, count, alpha, x, incx, y, incy);
	if (operation == Operation::scal)
		return scal(handle, count, alpha, y, incy);
	return copy(handle, count, x, incx, y, incy);
}

static Vector
input(Operation operation)
{
	const Element padding = element(scalar(pad, -pad));
	Vector x = {element(scalar(1 + precision_bit, -2)), padding,
	    element(scalar(-2, 3)), padding, element(scalar(5, -7))};

	if (operation == Operation::copy) {
		// Distinct NaN payloads and signed zero exercise both components.
		x.front() = std::bit_cast<Element>(std::array{quiet_nan | payload, sign_bit});
		x.back() = std::bit_cast<Element>(std::array{Bits{0}, quiet_nan | sign_bit | payload});
	}
	return x;
}

static Vector
destination(Operation operation)
{
	const Element padding = element(scalar(pad, -pad));
	const double first = operation == Operation::scal ? 9 + precision_bit : 9;

	return {element(scalar(first, 1)), padding, element(scalar(5, 2)), padding,
	    element(scalar(1, 3))};
}

static Vector
expected(const Vector &x, const Vector &initial, const Element &factor,
    Operation operation)
{
	Vector out = initial;
	for (int i = 0; i < storage; i += stride) {
		if (operation == Operation::copy) {
			std::memcpy(&out[i], &x[last - i], sizeof(Element));
		} else if (operation == Operation::scal) {
			out[i] = element(value(factor) * value(initial[i]));
		} else {
			out[i] = element(value(factor) * value(x[last - i]) + value(initial[i]));
		}
	}
	return out;
}

static void
check_storage(const Vector &actual, const Vector &want)
{
	assert(std::memcmp(actual.data(), want.data(), sizeof(actual)) == 0);
}

#ifndef VECTOR_COMPLEX_DEVICE
static void
check_validation(const Call &call, const Vector &out, const Vector &initial)
{
	Call bad = call;
	bad.handle = nullptr;
	assert(bad.invoke() == CUBLAS_STATUS_NOT_INITIALIZED);
	bad = call;
	bad.count = 0;
	bad.x = nullptr;
	bad.y = nullptr;
	assert(bad.invoke() == CUBLAS_STATUS_SUCCESS);
	bad = call;
	bad.x = nullptr;
	assert(bad.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	bad = call;
	bad.y = nullptr;
	assert(bad.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	for (int Call::*inc : {&Call::incx, &Call::incy}) {
		bad = call;
		bad.*inc = 0;
		assert(bad.invoke() == CUBLAS_STATUS_INVALID_VALUE);
		bad.count = std::numeric_limits<int>::max();
		bad.*inc = std::numeric_limits<int>::min();
		assert(bad.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	}
	bad = call;
	bad.x = reinterpret_cast<const Element *>(UINTPTR_MAX);
	assert(bad.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	check_storage(out, initial);
}

static void
check_host(Operation operation, cublasHandle_t handle)
{
	const Vector x = input(operation), initial = destination(operation);
	const Element alpha = element(scalar(2, -3));
	Vector y = initial;
	Call call{.handle = handle, .operation = operation, .x = x.data(),
	    .alpha = &alpha, .y = y.data()};
	const Vector want = expected(x, initial, alpha, operation);

	if (operation == Operation::copy) {
		call.incx = stride;
		call.incy = -stride;
	}
	check_validation(call, y, initial);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	if (operation == Operation::axpy) {
		assert(call.invoke() == CUBLAS_STATUS_NOT_SUPPORTED);
		assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
		    CUBLAS_STATUS_SUCCESS);
		Call test = call;
		test.alpha = nullptr;
		assert(test.invoke() == CUBLAS_STATUS_INVALID_VALUE);
		const Element zero = element(scalar(0));
		const double nan = std::numeric_limits<double>::quiet_NaN();
		const Element poison = element(scalar(nan, nan));
		test.count = 1;
		test.alpha = &zero;
		test.x = &poison;
		assert(test.invoke() == CUBLAS_STATUS_SUCCESS);
		check_storage(y, initial);
	}
	assert(call.invoke() == CUBLAS_STATUS_SUCCESS);
	check_storage(y, want);
	if (operation == Operation::copy) {
		call.x = y.data();
		call.incx = call.incy = stride;
		assert(call.invoke() == CUBLAS_STATUS_SUCCESS);
		check_storage(y, want);
	}
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
}
static void
check_scal_host(cublasHandle_t handle)
{
	const Vector initial = destination(Operation::scal);
	const Element alpha = element(scalar(2, -3));
	Vector y = initial;
	Call call{.handle = handle, .operation = Operation::scal, .x = nullptr,
	    .alpha = &alpha, .y = y.data()};
	const Vector want = expected(initial, initial, alpha, Operation::scal);

	assert(scal(nullptr, logical_size, &alpha, y.data(), stride) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(scal(handle, 0, nullptr, nullptr, stride) == CUBLAS_STATUS_SUCCESS);
	assert(scal(handle, logical_size, nullptr, nullptr, 0) == CUBLAS_STATUS_SUCCESS);
	assert(scal(handle, logical_size, nullptr, nullptr, -stride) == CUBLAS_STATUS_SUCCESS);
	assert(scal(handle, logical_size, nullptr, y.data(), stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(scal(handle, logical_size, &alpha, nullptr, stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	constexpr int oversized = std::numeric_limits<int>::max();
	assert(scal(handle, oversized, &alpha, y.data(), oversized) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(call.invoke() == CUBLAS_STATUS_NOT_SUPPORTED);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	check_storage(y, initial);

	assert(call.invoke() == CUBLAS_STATUS_SUCCESS);
	check_storage(y, want);

	const Element zero = element(scalar(0));
	call.alpha = &zero;
	assert(call.invoke() == CUBLAS_STATUS_SUCCESS);
	for (int i = 0; i < storage; i++) {
		const Scalar want_value = i % stride == 0 ? scalar(0) :
		    value(initial[i]);

		expect(y[i], want_value);
	}
}
#else
static Element *
upload(const Element *source, size_t bytes, cudaStream_t stream)
{
	void *device;

	assert(cudaMalloc(&device, bytes) == cudaSuccess);
	assert(cudaMemcpyAsync(device, source, bytes, cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	return static_cast<Element *>(device);
}

static void
check_launch(const Call &call, cudaStream_t stream, const Vector &initial,
    const Vector &want)
{
	assert(cudaMemcpyAsync(call.y, initial.data(), sizeof(initial),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	Call bad = call;
	if (call.operation == Operation::scal) {
		bad.incy = 0;
		assert(bad.invoke() == CUBLAS_STATUS_SUCCESS);
		bad.incy = -stride;
		assert(bad.invoke() == CUBLAS_STATUS_SUCCESS);
	} else {
		bad.incx = 0;
		assert(bad.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	}
	if (call.operation != Operation::copy) {
		bad = call;
		bad.alpha = nullptr;
		assert(bad.invoke() == CUBLAS_STATUS_INVALID_VALUE);
	}
	assert(cudaGetDevice(nullptr) == cudaErrorInvalidValue);
	const cublasStatus_t status = call.invoke();
	if (status != CUBLAS_STATUS_SUCCESS) {
		const char *reason = cudaNativeLastFailureReason();

		std::fprintf(stderr, "complex update launch: %s (%s)\n",
		    cublasGetStatusString(status), reason ? reason : "no CUDA diagnostic");
	}
	assert(status == CUBLAS_STATUS_SUCCESS);
	assert(cudaGetLastError() == cudaErrorInvalidValue);
	Vector actual{};
	assert(cudaMemcpyAsync(actual.data(), call.y, sizeof(actual),
	    cudaMemcpyDeviceToHost, stream) == cudaSuccess);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	check_storage(actual, want);
}

static void
check_refused_launch(const Call &call, cudaStream_t stream)
{
	cudaStream_t closed;

	assert(cudaStreamCreate(&closed) == cudaSuccess);
	assert(cudaStreamDestroy(closed) == cudaSuccess);
	assert(cublasSetStream(call.handle, closed) == CUBLAS_STATUS_SUCCESS);
	assert(call.invoke() == CUBLAS_STATUS_EXECUTION_FAILED);
	(void)cudaGetLastError();
	assert(cublasSetStream(call.handle, stream) == CUBLAS_STATUS_SUCCESS);
}

static void
check_device(Operation operation, cublasHandle_t handle, cudaStream_t stream,
    bool fake)
{
	const Vector x = input(operation), initial = destination(operation);
	const Element alpha = element(scalar(2, -3));
	const Vector want = fake ? initial : expected(x, initial, alpha, operation);
	Element *dx = upload(x.data(), sizeof(x), stream);
	Element *dy = upload(initial.data(), sizeof(initial), stream);
	Element *da = upload(&alpha, sizeof(alpha), stream);
	Call call{.handle = handle, .operation = operation, .x = dx,
	    .alpha = &alpha, .y = dy};

	if (operation == Operation::copy) {
		call.incx = stride;
		call.incy = -stride;
	}
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
	if (operation != Operation::copy)
		check_launch(call, stream, initial, want);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	call.alpha = da;
	check_launch(call, stream, initial, want);
	if (fake)
		check_refused_launch(call, stream);
	assert(cudaFree(da) == cudaSuccess);
	assert(cudaFree(dy) == cudaSuccess);
	assert(cudaFree(dx) == cudaSuccess);
}
#endif

int
main(int argc, char **argv)
{
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
#ifdef VECTOR_COMPLEX_DEVICE
	const bool fake = argc > 1 && std::strcmp(argv[1], "fake") == 0;
	cudaStream_t stream;

	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	check_device(Operation::axpy, handle, stream, fake);
	check_device(Operation::copy, handle, stream, fake);
	check_device(Operation::scal, handle, stream, fake);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
#else
	(void)argc;
	(void)argv;
	check_host(Operation::axpy, handle);
	check_host(Operation::copy, handle);
	check_scal_host(handle);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
#endif
}
