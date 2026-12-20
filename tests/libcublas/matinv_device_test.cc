// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstdio>

#include "inverse_device_fixture.h"
#include "matinv_fixture.h"

static void
check_status(cublasStatus_t status)
{
	if (status != CUBLAS_STATUS_SUCCESS)
		std::fprintf(stderr, "MATINV launch failed: %s (%s)\n",
		    cublasGetStatusString(status), cudaNativeLastFailureReason());
	assert(status == CUBLAS_STATUS_SUCCESS);
}

static void
verify_batch(cublasHandle_t h, cudaStream_t stream, bool fake)
{
	MatinvBatch before = make_matinv_batch();
	MatinvBatch after;
	const InverseDeviceBatch batch(before, stream);

	assert(invert_unfactored(h, invalid_max_order, batch.a, invalid_max_order,
	    batch.c, invalid_max_order, batch.values->info, members) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(invert_unfactored(h, order, batch.a, lda, batch.c, ldc, nullptr,
	    members) == CUBLAS_STATUS_INVALID_VALUE);
	check_status(invert_unfactored(h, 0, nullptr, 1, nullptr, 1, batch.values->info,
	    members));
	receive(after, batch.values, stream);
	for (int status : after.info)
		assert(status == (fake ? untouched : factorization_success));

	const auto call = [&] {
		return invert_unfactored(h, order, batch.a, lda, batch.c, ldc,
		    batch.values->info, members);
	};
	check_status(call());
	receive(after, batch.values, stream);
	check_matinv_batch(before, after, fake);
	if (fake)
		expect_closed_stream_failure(h, stream, call);
}

static void
verify_boundary(cublasHandle_t h, cudaStream_t stream, bool fake)
{
	const MatinvBoundary before = make_boundary_matrix();
	MatinvBoundary after;
	MatinvBoundary *device = upload(before, stream);
	const Element *input = device->a.data();
	Element *output = device->c.data();
	const Element **a_table = upload(input, stream);
	Element **c_table = upload(output, stream);

	check_status(invert_unfactored(h, max_order, a_table, max_ld, c_table,
	    max_ld, &device->info, 1));
	receive(after, device, stream);
	check_boundary_matrix(before, after, fake);
	assert(cudaFree(c_table) == cudaSuccess);
	assert(cudaFree(a_table) == cudaSuccess);
	assert(cudaFree(device) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, CUBLAS_POINTER_MODE_HOST,
	    {verify_batch, verify_boundary});
}
