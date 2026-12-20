// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include "solver_device_fixture.h"
#include "lu_test_fixture.h"

constexpr int order = 2, ld = order + 1;

#if defined(TEST_COMPLEX_DOUBLE)
const Scalar pivot_value = scalar(large_complex_divisor, large_complex_divisor);
const Scalar below_pivot = scalar(0.0, -large_complex_divisor);
const Scalar multiplier = scalar(-0.5, -0.5);
#else
const Scalar pivot_value = scalar(4.0, 1.0);
const Scalar below_pivot = scalar(0.0);
const Scalar multiplier = scalar(0.0);
#endif

struct Batch {
	Element matrices[members][ld * order];
	int pivots[members * order];
	int info[members];
};

static Batch
input_batch()
{
	return {
		.matrices = {
			{ element(below_pivot), element(pivot_value),
			    element(scalar(pad)), element(scalar(2, -1)),
			    element(scalar(6, 1)), element(scalar(pad)) },
			{ element(scalar(2)), element(scalar(1)),
			    element(scalar(pad)), element(scalar(4)),
			    element(scalar(2)), element(scalar(pad)) }
		},
		.pivots = { untouched, untouched, untouched, untouched },
		.info = { untouched, untouched }
	};
}

static void
verify_factorization(const Batch &out, const Batch &initial, bool fake)
{
	const Batch packed = {
		.matrices = {
			{ element(pivot_value), element(multiplier),
			    element(scalar(pad)), element(scalar(6, 1)),
			    element(scalar(2, -1) - multiplier * scalar(6, 1)),
			    element(scalar(pad)) },
			{ element(scalar(2)), element(scalar(0.5)),
			    element(scalar(pad)), element(scalar(4)),
			    element(scalar(0)), element(scalar(pad)) }
		},
		// The device pointer table reverses physical storage order.
		.pivots = { first_pivot_row, second_pivot_row,
		    second_pivot_row, second_pivot_row },
		.info = { singular_second_diagonal, factorization_success }
	};
	const Batch &expected = fake ? initial : packed;

	for (int batch = 0; batch < members; batch++) {
		for (int i = 0; i < ld * order; i++)
			expect(out.matrices[batch][i], value(expected.matrices[batch][i]));
		for (int i = 0; i < order; i++)
			assert(out.pivots[batch * order + i] ==
			    expected.pivots[batch * order + i]);
		assert(out.info[batch] == expected.info[batch]);
	}
}

static void
check_diagnostics(cublasHandle_t handle, cudaStream_t stream, Batch *device,
    Element *const *table, bool fake)
{
	constexpr int negative_order = -1;
	Batch out;

	assert(factorize(handle, negative_order, table, ld, device->pivots,
	    device->info, members) == CUBLAS_STATUS_INVALID_VALUE);
	receive(out, device, stream);
	for (int i = 0; i < members; i++)
		assert(out.info[i] == (fake ? untouched : invalid_order_argument));
	assert(factorize(handle, 0, nullptr, 1, nullptr, device->info, members) ==
	    CUBLAS_STATUS_SUCCESS);
	receive(out, device, stream);
	for (int i = 0; i < members; i++)
		assert(out.info[i] == (fake ? untouched : factorization_success));
}

static void
test_factorization(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	const Batch initial = input_batch();
	Batch out;

	Batch *device = upload(initial, stream);
	Element *table[] = { device->matrices[1], device->matrices[0] };
	Element **device_table = upload(table, members, stream);

	assert(factorize(nullptr, order, device_table, ld, device->pivots,
	    device->info, members) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(factorize(handle, order, device_table, ld, device->pivots, nullptr,
	    members) == CUBLAS_STATUS_INVALID_VALUE);
	check_diagnostics(handle, stream, device, device_table, fake);
	assert(factorize(handle, order, device_table, ld, device->pivots,
	    device->info, members) == CUBLAS_STATUS_SUCCESS);
	receive(out, device, stream);
	verify_factorization(out, initial, fake);

	cudaStream_t destroyed;
	assert(cudaStreamCreate(&destroyed) == cudaSuccess);
	assert(cublasSetStream(handle, destroyed) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(destroyed) == cudaSuccess);
	assert(factorize(handle, order, device_table, ld, device->pivots,
	    device->info, members) == CUBLAS_STATUS_EXECUTION_FAILED);
	assert(cudaFree(device_table) == cudaSuccess);
	assert(cudaFree(device) == cudaSuccess);
}

int
main(int argc, char *argv[])
{
	return run_solver_device_fixture(argc, argv, test_factorization);
}
