// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstdio>

#include "qr_fixture.h"
#include "solver_device_fixture.h"

static void
verify_device(cublasHandle_t h, cudaStream_t stream, bool fake)
{
	const QrMatrix originals[] = {make_input(max_rows, false),
	    make_input(max_rows, true)};
	QrMatrix outputs[members];
	QrMatrix *device = upload(originals, members, stream);
	Element *a[] = {device[1].packed.data(), device[0].packed.data()};
	Element *tau[] = {device[1].tau.data(), device[0].tau.data()};
	Element **device_a = upload(a, members, stream);
	Element **device_tau = upload(tau, members, stream);
	int info = untouched;

	assert(qr_factor(h, max_rows, cols, device_a, leading, nullptr, &info,
	    members) == CUBLAS_STATUS_INVALID_VALUE);
	constexpr int tau_argument = -6;
	assert(info == tau_argument);
	assert(qr_factor(h, max_rows, 0, nullptr, leading, nullptr, &info, members) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == no_error);
	const cublasStatus_t status = qr_factor(h, max_rows, cols, device_a,
	    leading, device_tau, &info, members);
	if (status != CUBLAS_STATUS_SUCCESS)
		std::fprintf(stderr, "GEQRF launch failed: %s (%s)\n",
		    cublasGetStatusString(status), cudaNativeLastFailureReason());
	assert(status == CUBLAS_STATUS_SUCCESS);
	assert(info == no_error);
	receive(outputs, device, members, stream);
	for (int batch = 0; batch < members; batch++) {
		if (fake)
			check_untouched(outputs[batch], originals[batch]);
		else
			check_reconstruction(outputs[batch], originals[batch], max_rows);
	}
	if (fake)
		expect_closed_stream_failure(h, stream, [&] {
			return qr_factor(h, max_rows, cols, device_a, leading, device_tau,
			    &info, members);
		});
	assert(cudaFree(device_tau) == cudaSuccess);
	assert(cudaFree(device_a) == cudaSuccess);
	assert(cudaFree(device) == cudaSuccess);
}

int
main(int argc, char **argv)
{
	return run_solver_device_fixture(argc, argv, verify_device);
}
