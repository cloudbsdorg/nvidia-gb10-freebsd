// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include "solver_device_fixture.h"
#include "lu_test_fixture.h"

#if defined(TEST_FLOAT)
constexpr auto solve = cublasSgetrsBatched;
#elif defined(TEST_DOUBLE)
constexpr auto solve = cublasDgetrsBatched;
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto solve = cublasZgetrsBatched;
#else
constexpr auto solve = cublasCgetrsBatched;
#endif

constexpr int single_cell = 1;
constexpr int single_member = 1;
constexpr int success_info = 0;
constexpr int initial_info = -99;

static void
test(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
#if defined(TEST_COMPLEX_DOUBLE)
	const Element a = element(scalar(large_complex_divisor, large_complex_divisor));
	const Element b = element(scalar(large_complex_divisor, -large_complex_divisor));
	const Scalar solution = scalar(1.0);
#else
	const Element a = element(scalar(2.0, 1.0));
	const Element b = element(scalar(7.0, 2.0));
	const Scalar solution = value(b) / std::conj(value(a));
#endif
	Element actual;
	int info = initial_info;
	Element *device_a = upload(a, stream);
	const Element *a_entry = device_a;
	Element *device_b = upload(b, stream);
	const Element **lhs = upload(a_entry, stream);
	Element **rhs = upload(device_b, stream);
	int *pivot = upload(first_pivot_row, stream);

	assert(solve(nullptr, CUBLAS_OP_C, single_cell, single_cell,
	    lhs, single_cell, pivot, rhs, single_cell, &info,
	    single_member) == CUBLAS_STATUS_NOT_INITIALIZED);
	// A successful launch must not use an unrelated runtime error.
	if (fake)
		assert(cudaGetDevice(nullptr) == cudaErrorInvalidValue);
	assert(solve(handle, CUBLAS_OP_C, single_cell, single_cell,
	    lhs, single_cell, pivot, rhs, single_cell, &info,
	    single_member) == CUBLAS_STATUS_SUCCESS);
	if (fake)
		assert(cudaGetLastError() == cudaErrorInvalidValue);
	assert(info == success_info);
	download(actual, device_b, stream);
	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	expect(actual, fake ? value(b) : solution);

	if (fake)
		expect_closed_stream_failure(handle, stream, [&] {
			return solve(handle, CUBLAS_OP_C, single_cell, single_cell,
			    lhs, single_cell, pivot, rhs, single_cell, &info,
			    single_member);
		});

	assert(cudaFree(pivot) == cudaSuccess);
	assert(cudaFree(rhs) == cudaSuccess);
	assert(cudaFree(lhs) == cudaSuccess);
	assert(cudaFree(device_b) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, test);
}
