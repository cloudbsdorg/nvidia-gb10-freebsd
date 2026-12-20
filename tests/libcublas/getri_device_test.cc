// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstdio>

#include "inverse_device_fixture.h"

static void
verify_device(cublasHandle_t h, cudaStream_t stream, bool fake)
{
	InverseBatch before = make_inverse_batch();
	InverseBatch after;
	const InverseDeviceBatch batch(before, stream);

	assert(invert(h, order, batch.a, order - 1, batch.values->pivots, batch.c, ldc,
	    batch.values->info, members) == CUBLAS_STATUS_INVALID_VALUE);
	assert(invert(h, order, batch.a, lda, batch.values->pivots, batch.c, ldc,
	    nullptr, members) == CUBLAS_STATUS_INVALID_VALUE);
	assert(invert(h, 0, nullptr, 1, nullptr, nullptr, 1, batch.values->info,
	    members) == CUBLAS_STATUS_SUCCESS);
	receive(after, batch.values, stream);
	for (int info : after.info)
		assert(info == (fake ? untouched : factorization_success));
	const auto call = [&] {
		return invert(h, order, batch.a, lda, batch.values->pivots, batch.c, ldc,
		    batch.values->info, members);
	};
	const auto status = call();
	if (status != CUBLAS_STATUS_SUCCESS)
		std::fprintf(stderr, "GETRI launch failed: %s (%s)\n",
		    cublasGetStatusString(status), cudaNativeLastFailureReason());
	assert(status == CUBLAS_STATUS_SUCCESS);
	receive(after, batch.values, stream);
	check_outputs(before, after, true, fake);
	if (fake)
		expect_closed_stream_failure(h, stream, call);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, verify_device);
}
