// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <vector>

#include "solver_device_fixture.h"
#include "solver_numeric_fixture.h"

#if defined(TEST_DOUBLE)
constexpr auto solve = cublasDtrsmBatched;
#elif defined(TEST_COMPLEX)
constexpr auto solve = cublasCtrsmBatched;
#elif defined(TEST_COMPLEX_DOUBLE)
constexpr auto solve = cublasZtrsmBatched;
#endif

constexpr int cell = 1;

static cublasStatus_t
call(cublasHandle_t handle, const Element *alpha,
    const Element *const a[], Element *const b[], int count)
{
	return solve(handle, CUBLAS_SIDE_RIGHT, CUBLAS_FILL_MODE_UPPER,
	    CUBLAS_OP_C, CUBLAS_DIAG_NON_UNIT, cell, cell, alpha, a, cell,
	    b, cell, count);
}

static void
test_operation(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const Element alpha = element(scalar(2.0, -1.0));
	const Element zero = element(scalar(0.0));
	const Element a[members] = {element(scalar(4.0, 1.0)),
	    element(scalar(5.0, -2.0))};
	const Element b[members] = {element(scalar(6.0, 2.0)),
	    element(scalar(11.0, 3.0))};
	Element actual[members];
	Element *device_alpha = upload(&alpha, cell, stream);
	Element *device_a = upload(a, members, stream);
	Element *device_b = upload(b, members, stream);
	const Element *a_array[members] = {device_a + cell, device_a};
	Element *b_array[members] = {device_b, device_b + cell};
	const Element **device_a_array = upload(a_array, members, stream);
	Element **device_b_array = upload(b_array, members, stream);

	assert(call(nullptr, device_alpha, device_a_array, device_b_array, members)
	    == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(call(handle, nullptr, device_a_array, device_b_array, members)
	    == CUBLAS_STATUS_INVALID_VALUE);
	assert(call(handle, device_alpha, device_a_array, nullptr, members)
	    == CUBLAS_STATUS_INVALID_VALUE);
	assert(call(handle, device_alpha, device_a_array, device_b_array, members)
	    == CUBLAS_STATUS_SUCCESS);
	receive(actual, device_b, members, stream);
	for (int member = 0; member < members; member++)
		expect(actual[member], fake ? value(b[member]) :
		    value(alpha) * value(b[member]) /
		    std::conj(value(a[members - 1 - member])));

	assert(cudaMemcpyAsync(device_alpha, &zero, sizeof(zero),
	    cudaMemcpyHostToDevice, stream) == cudaSuccess);
	assert(cudaMemcpyAsync(device_b, b, sizeof(b), cudaMemcpyHostToDevice,
	    stream) == cudaSuccess);
	assert(call(handle, device_alpha, nullptr, device_b_array, members) ==
	    CUBLAS_STATUS_SUCCESS);
	receive(actual, device_b, members, stream);
	for (int member = 0; member < members; member++)
		expect(actual[member], fake ? value(b[member]) : value(zero));

	assert(cudaFree(device_b_array) == cudaSuccess);
	assert(cudaFree(device_a_array) == cudaSuccess);
	assert(cudaFree(device_b) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
	assert(cudaFree(device_alpha) == cudaSuccess);
}

static void
test_split(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	// The driver limits grid dimension z to 65,535 blocks per launch.
	constexpr int grid_depth_limit = 65535, batch = grid_depth_limit + 1;
	const Element initial = element(scalar(pad));
	const Element zero = element(scalar(0.0));
	const Scalar wanted = fake ? value(initial) : value(zero);
	std::vector<Element> rhs(batch, initial);
	std::vector<Element *> table(batch);
	Element *device_rhs = upload(rhs.data(), rhs.size(), stream);
	Element *device_alpha = upload(&zero, cell, stream);

	for (int member = 0; member < batch; member++)
		table[member] = device_rhs + member;
	Element **device_table = upload(table.data(), table.size(), stream);

	if (fake)
		assert(cudaGetDevice(nullptr) == cudaErrorInvalidValue);
	assert(call(handle, device_alpha, nullptr, device_table, batch) ==
	    CUBLAS_STATUS_SUCCESS);
	if (fake)
		assert(cudaGetLastError() == cudaErrorInvalidValue);
	receive(rhs.data(), device_rhs, rhs.size(), stream);
	for (const Element &entry : rhs)
		expect(entry, wanted);

	if (fake) {
		expect_closed_stream_failure(handle, stream, [&] {
			return call(handle, device_alpha, nullptr, device_table, batch);
		});
	}

	assert(cudaFree(device_table) == cudaSuccess);
	assert(cudaFree(device_alpha) == cudaSuccess);
	assert(cudaFree(device_rhs) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, CUBLAS_POINTER_MODE_DEVICE,
	    {test_operation, test_split});
}
