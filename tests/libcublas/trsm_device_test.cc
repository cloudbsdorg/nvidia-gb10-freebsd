// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include "solver_device_fixture.h"
#include "solver_numeric_fixture.h"

#if defined(TEST_DOUBLE)
#include <cuda.h>
#endif

#if defined(TEST_FLOAT)
constexpr auto solve = cublasStrsm;
#elif defined(TEST_DOUBLE)
constexpr auto solve = cublasDtrsm;
#elif defined(TEST_COMPLEX)
constexpr auto solve = cublasCtrsm;
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto solve = cublasZtrsm;
#endif

static void
test_factors(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	constexpr int cell = 1;
	const Element alpha = element(scalar(2.0, -1.0));
	const Element a = element(scalar(4.0, 1.0));
	const Element b = element(scalar(6.0, 2.0));
	const Element zero = element(scalar(0.0));
	Element *device_alpha = upload(alpha, stream);
	Element *device_a = upload(a, stream);
	Element *device_b = upload(b, stream);
	Element actual;

	const auto call = [&](cublasHandle_t h, const Element *factor,
	    const Element *lhs, Element *rhs) {
		return solve(h, CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_UPPER,
		    CUBLAS_OP_C, CUBLAS_DIAG_NON_UNIT, cell, cell, factor,
		    lhs, cell, rhs, cell);
	};
	assert(call(nullptr, device_alpha, device_a, device_b) ==
	    CUBLAS_STATUS_NOT_INITIALIZED);
	assert(call(handle, nullptr, device_a, device_b) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(call(handle, device_alpha, device_a, nullptr) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	if (fake)
		assert(cudaGetDevice(nullptr) == cudaErrorInvalidValue);
	assert(call(handle, device_alpha, device_a, device_b) ==
	    CUBLAS_STATUS_SUCCESS);
	if (fake)
		assert(cudaGetLastError() == cudaErrorInvalidValue);
	receive(actual, device_b, stream);
	expect(actual, fake ? value(b) : value(alpha) * value(b) / std::conj(value(a)));

	// Device alpha is overwritten on the stream before the next call.
	assert(cudaMemcpyAsync(device_alpha, &zero, sizeof(zero),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cudaMemcpyAsync(device_b, &b, sizeof(b), cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	assert(call(handle, device_alpha, nullptr, device_b) ==
	    CUBLAS_STATUS_SUCCESS);
	receive(actual, device_b, stream);
	expect(actual, fake ? value(b) : value(zero));

	if (fake) {
		expect_closed_stream_failure(handle, stream, [&] {
			return call(handle, device_alpha, nullptr, device_b);
		});
		receive(actual, device_b, stream);
		expect(actual, value(b));
	}

	assert(cudaFree(device_b) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
	assert(cudaFree(device_alpha) == cudaSuccess);
}

static void
test_right(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	// X * [[1,2],[0,1]] = 2 * [3,11] implies X = [6,10].
	constexpr int rhs_rows = 1, order = 2, rhs_ld = rhs_rows + 1;
	const Element alpha = element(scalar(2.0));
	const Element poison = element(scalar(std::numeric_limits<double>::quiet_NaN()));
	const Element padding = element(scalar(pad));
	const Element a[order * order] = {
		poison, poison, element(scalar(2.0)), poison
	};
	const Element b[rhs_ld * order] = {
		element(scalar(3.0)), padding, element(scalar(11.0)), padding
	};
	const std::array<Scalar, order> solution = {scalar(6.0), scalar(10.0)};
	auto *device_a = upload(a, stream);
	auto *device_b = upload(b, stream);
	Element *device_alpha = upload(alpha, stream);
	Element actual[rhs_ld * order];

	assert(solve(handle, CUBLAS_SIDE_RIGHT, CUBLAS_FILL_MODE_UPPER,
	    CUBLAS_OP_N, CUBLAS_DIAG_UNIT, rhs_rows, order, device_alpha,
	    *device_a, order, *device_b, rhs_ld) == CUBLAS_STATUS_SUCCESS);
	receive(actual, device_b, stream);
	for (int col = 0; col < order; col++) {
		expect(actual[col * rhs_ld],
		    fake ? value(b[col * rhs_ld]) : solution[col]);
		expect(actual[col * rhs_ld + rhs_rows], value(padding));
	}

	assert(cudaFree(device_alpha) == cudaSuccess);
	assert(cudaFree(device_b) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
}

#if defined(TEST_DOUBLE)
static void
test_unused_large_a(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	if (!fake)
		return;

	// One RHS fits in address space, while its square coefficient matrix
	// exceeds the FP64 pointer-difference limit. The fake provider records
	// the launch without touching this reserved, unbacked device range.
	constexpr int order = std::numeric_limits<int>::max();
	constexpr int rhs = 1;
	constexpr size_t bytes = (static_cast<size_t>(order) + 1) * sizeof(Element);
	const Element zero = element(scalar(0.0));
	const Element one = element(scalar(1.0));
	CUdeviceptr out;

	assert(cuMemAddressReserve(&out, bytes, 0, 0, 0) == CUDA_SUCCESS);
	auto *output = reinterpret_cast<Element *>(out);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) == CUBLAS_STATUS_SUCCESS);
	assert(solve(handle, CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_UPPER,
	    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, order, rhs, &one, output, order,
	    output, order) == CUBLAS_STATUS_INVALID_VALUE);
	assert(solve(handle, CUBLAS_SIDE_LEFT, CUBLAS_FILL_MODE_UPPER,
	    CUBLAS_OP_N, CUBLAS_DIAG_NON_UNIT, order, rhs, &zero, nullptr, order,
	    output, order) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	assert(cuMemAddressFree(out, bytes) == CUDA_SUCCESS);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) == CUBLAS_STATUS_SUCCESS);
}
#endif

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, CUBLAS_POINTER_MODE_DEVICE,
	    {test_factors, test_right,
#if defined(TEST_DOUBLE)
	     test_unused_large_a,
#endif
	    });
}
