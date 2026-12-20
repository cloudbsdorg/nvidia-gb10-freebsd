/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <array>
#include <cassert>
#include <climits>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include <cublas_v2.h>

#ifdef VECTOR_SWAP_DEVICE
#include "device_copy_fixture.h"
#endif

namespace {

constexpr int length = 3;
constexpr int increment = 2;
constexpr int unit_stride = 1;
constexpr size_t storage = 1 + (length - 1) * increment;

template <class T>
using Vector = std::array<T, storage>;

template <class T>
using Swap = cublasStatus_t (*)(cublasHandle_t, int, T *, int, T *, int);

template <class T>
void
compare(const Vector<T> &actual, const Vector<T> &expected)
{
	assert(std::memcmp(actual.data(), expected.data(), sizeof(actual)) == 0);
}

template <class T>
Vector<T>
expected_output(Vector<T> original, const Vector<T> &other, int dest_step,
    int source_step)
{
	int dest = dest_step < 0 ? -(length - 1) * dest_step : 0;
	int source = source_step < 0 ? -(length - 1) * source_step : 0;

	for (int i = 0; i < length; i++) {
		original[dest] = other[source];
		dest += dest_step;
		source += source_step;
	}
	return (original);
}

template <class T>
void
check_invalid(Swap<T> swap, cublasHandle_t handle,
    const Vector<T> &initial_x, const Vector<T> &initial_y)
{
	auto x = initial_x;
	auto y = initial_y;

	assert(swap(nullptr, length, x.data(), increment, y.data(), increment) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(swap(handle, 0, nullptr, 0, nullptr, 0) == CUBLAS_STATUS_SUCCESS);
	assert(swap(handle, -1, nullptr, 0, nullptr, 0) == CUBLAS_STATUS_SUCCESS);
	assert(swap(handle, length, nullptr, increment, y.data(), increment) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(swap(handle, length, x.data(), increment, nullptr, increment) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(swap(handle, length, x.data(), 0, y.data(), increment) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(swap(handle, length, x.data(), increment, y.data(), 0) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(swap(handle, INT_MAX, x.data(), INT_MIN, y.data(), increment) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(swap(handle, INT_MAX, x.data(), increment, y.data(), INT_MAX) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	const auto wrapped = reinterpret_cast<T *>(UINTPTR_MAX);
	assert(swap(handle, length, wrapped, increment, y.data(), increment) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(swap(handle, length, x.data(), increment, wrapped, increment) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(swap(handle, length, x.data(), -increment, x.data(), increment) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(swap(handle, length, x.data(), unit_stride, x.data() + 1, unit_stride) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	compare(x, initial_x);
	compare(y, initial_y);
}

template <class T>
void
check_exchange(Swap<T> swap, cublasHandle_t handle,
    const Vector<T> &initial_x, const Vector<T> &initial_y, int incx,
    int incy, bool fake)
{
	auto x = initial_x;
	auto y = initial_y;
	T *work_x = x.data();
	T *work_y = y.data();
#ifdef VECTOR_SWAP_DEVICE
	cudaStream_t stream;
	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);
	work_x = static_cast<T *>(fixture_upload(x.data(), sizeof(x), stream));
	work_y = static_cast<T *>(fixture_upload(y.data(), sizeof(y), stream));
#endif

	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(swap(handle, length, work_x, incx, work_y, incy) ==
	    CUBLAS_STATUS_SUCCESS);

#ifdef VECTOR_SWAP_DEVICE
	fixture_receive(x.data(), work_x, sizeof(x), stream);
	fixture_receive(y.data(), work_y, sizeof(y), stream);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
	if (fake) {
		assert(swap(handle, length, work_x, increment, work_y, increment) ==
		    CUBLAS_STATUS_EXECUTION_FAILED);
	}
	assert(cudaFree(work_x) == cudaSuccess);
	assert(cudaFree(work_y) == cudaSuccess);
#endif
	compare(x, fake ? initial_x : expected_output(initial_x, initial_y, incx, incy));
	compare(y, fake ? initial_y : expected_output(initial_y, initial_x, incy, incx));
}

template <class T>
constexpr T
value(double real, double imaginary)
{
	if constexpr (std::is_same_v<T, cuComplex>)
		return (T{static_cast<float>(real), static_cast<float>(imaginary)});
	else if constexpr (std::is_same_v<T, cuDoubleComplex>)
		return (T{real, imaginary});
	else
		return (static_cast<T>(real));
}

template <class T>
void
check_type(Swap<T> swap, cublasHandle_t handle, bool fake, bool unavailable)
{
	const Vector<T> x = {
	    value<T>(-0.0, 1), value<T>(21, 22), value<T>(3, 4),
	    value<T>(23, 24), value<T>(5, -0.0)
	};
	const Vector<T> y = {
	    value<T>(6, 7), value<T>(31, 32), value<T>(8, 9),
	    value<T>(33, 34), value<T>(-11, 12)
	};
	check_invalid(swap, handle, x, y);
	if (unavailable) {
		auto actual_x = x;
		auto actual_y = y;
		assert(swap(handle, length, actual_x.data(), increment,
		    actual_y.data(), increment) == CUBLAS_STATUS_NOT_SUPPORTED);
		compare(actual_x, x);
		compare(actual_y, y);
		return;
	}
#ifdef VECTOR_SWAP_DEVICE
	check_exchange(swap, handle, x, y, -increment, increment, fake);
#else
	const int strides[][2] = {
	    { increment, increment }, { -increment, increment },
	    { increment, -increment }, { -increment, -increment },
	    { unit_stride, unit_stride }
	};
	for (const auto &pair : strides)
		check_exchange(swap, handle, x, y, pair[0], pair[1], fake);

	/* Identical views are harmless. Interleaved views have distinct cells. */
	auto shared = x;
	assert(swap(handle, length, shared.data(), increment, shared.data(),
	    increment) == CUBLAS_STATUS_SUCCESS);
	compare(shared, x);
	constexpr int interleaved_count = length - 1;
	auto interleaved = x;
	for (int i = 0; i < interleaved_count; i++) {
		const int at = i * increment;
		interleaved[at] = x[at + 1];
		interleaved[at + 1] = x[at];
	}
	assert(swap(handle, interleaved_count, shared.data(), increment,
	    shared.data() + 1, increment) == CUBLAS_STATUS_SUCCESS);
	compare(shared, interleaved);
#endif
}

}

int
main(int argc, char **argv)
{
	const bool fake = argc > 1 && std::strcmp(argv[1], "fake") == 0;
	const bool unavailable = argc > 1 && std::strcmp(argv[1], "unavailable") == 0;
	cublasHandle_t handle;

	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	check_type(cublasSswap, handle, fake, unavailable);
	check_type(cublasDswap, handle, fake, unavailable);
	check_type(cublasCswap, handle, fake, unavailable);
	check_type(cublasZswap, handle, fake, unavailable);
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
