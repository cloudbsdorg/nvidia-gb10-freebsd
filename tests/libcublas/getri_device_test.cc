// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstdio>

#include "getri_fixture.h"
#include "solver_device_fixture.h"

static void
verify_device(cublasHandle_t h, cudaStream_t stream, bool fake)
{
	const InverseBatch before = make_inverse_batch();
	InverseBatch after;
	InverseBatch *device = upload(before, stream);
	const Element *a[] = {device->a[1].data(), device->a[0].data()};
	Element *c[] = {device->c[1].data(), device->c[0].data()};
	const Element **a_table = upload(a, members, stream);
	Element **c_table = upload(c, members, stream);

	assert(invert(h, order, a_table, order - 1, device->pivots, c_table, ldc,
	    device->info, members) == CUBLAS_STATUS_INVALID_VALUE);
	assert(invert(h, order, a_table, lda, device->pivots, c_table, ldc,
	    nullptr, members) == CUBLAS_STATUS_INVALID_VALUE);
	assert(invert(h, 0, nullptr, 1, nullptr, nullptr, 1, device->info,
	    members) == CUBLAS_STATUS_SUCCESS);
	receive(after, device, stream);
	for (int info : after.info)
		assert(info == (fake ? untouched : factorization_success));
	const auto call = [&] {
		return invert(h, order, a_table, lda, device->pivots, c_table, ldc,
		    device->info, members);
	};
	const auto status = call();
	if (status != CUBLAS_STATUS_SUCCESS)
		std::fprintf(stderr, "GETRI launch failed: %s (%s)\n",
		    cublasGetStatusString(status), cudaNativeLastFailureReason());
	assert(status == CUBLAS_STATUS_SUCCESS);
	receive(after, device, stream);
	check_outputs(before, after, true, fake);
	if (fake)
		expect_closed_stream_failure(h, stream, call);
	assert(cudaFree(c_table) == cudaSuccess);
	assert(cudaFree(a_table) == cudaSuccess);
	assert(cudaFree(device) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, verify_device);
}
