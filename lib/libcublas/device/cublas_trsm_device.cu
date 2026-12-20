// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_backend.h"
#include "trsm_math.h"

/* One thread owns the in-place substitutions of one right-hand side. */
static constexpr unsigned TRSM_BLOCK_THREADS = 128;

template<bool PointerArrays>
static __global__ void
trsm_kernel(struct cb_trsm_job job, int first)
{
	job.batch.pointer_arrays = PointerArrays;
	const unsigned rhs = blockIdx.x * blockDim.x + threadIdx.x;

	if (rhs < static_cast<unsigned>(job.rhs_count))
		cb_trsm_rhs_member(&job, static_cast<int>(rhs),
		    first + static_cast<int>(blockIdx.z));
}

extern "C" cublasStatus_t
cb_device_trsm(const struct cb_trsm_job *job)
{
	const unsigned rhs = static_cast<unsigned>(job->rhs_count);
	const unsigned blocks = (rhs + TRSM_BLOCK_THREADS - 1) /
	    TRSM_BLOCK_THREADS;

	struct cb_trsm_job launch_job = *job;
	int first = 0;
	const void *kernel = job->batch.pointer_arrays ?
	    (const void *)trsm_kernel<true> :
	    (const void *)trsm_kernel<false>;
	void *args[] = { &launch_job, &first };

	for (; first < job->batch.count;) {
		const int count = cb_run_count(job->batch.count, first);
		const dim3 grid(blocks, 1, count);

		const cudaError_t result = cudaLaunchKernel(kernel,
		    grid, dim3(TRSM_BLOCK_THREADS), args, 0, job->stream);

		if (result != cudaSuccess)
			return (CUBLAS_STATUS_EXECUTION_FAILED);
		first += count;
	}
	return (CUBLAS_STATUS_SUCCESS);
}
