// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "trsm_math.h"

/* One thread owns the in-place substitutions of one right-hand side. */
static constexpr unsigned TRSM_BLOCK_THREADS = 128;

static __global__ void
trsm_kernel(struct cb_trsm_job job)
{
	const unsigned rhs = blockIdx.x * blockDim.x + threadIdx.x;

	if (rhs < static_cast<unsigned>(job.rhs_count))
		cb_trsm_rhs(&job, static_cast<int>(rhs));
}

extern "C" cublasStatus_t
cb_device_trsm(const struct cb_trsm_job *job)
{
	const unsigned rhs = static_cast<unsigned>(job->rhs_count);
	const unsigned blocks = (rhs + TRSM_BLOCK_THREADS - 1) /
	    TRSM_BLOCK_THREADS;

	struct cb_trsm_job launch_job = *job;
	void *args[] = { &launch_job };
	const cudaError_t result = cudaLaunchKernel((const void *)trsm_kernel,
	    dim3(blocks), dim3(TRSM_BLOCK_THREADS), args, 0, job->stream);

	return (result == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
