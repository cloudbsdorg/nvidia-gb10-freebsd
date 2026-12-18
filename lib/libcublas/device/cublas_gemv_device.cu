// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_backend.h"
#include "gemv_math.h"

/* One thread per output vector element; each thread reduces one dot product. */
static constexpr unsigned GEMV_BLOCK_THREADS = 128;

static __global__ void
gemv_kernel(struct cb_gemv_job job, int first)
{
	const unsigned row = blockIdx.x * blockDim.x + threadIdx.x;

	if (row < static_cast<unsigned>(job.outputs)) {
		cb_gemv_batch_member(&job, first + static_cast<int>(blockIdx.z));
		cb_gemv_cell(&job, static_cast<int>(row));
	}
}

extern "C" cublasStatus_t
cb_device_gemv(const struct cb_gemv_job *job)
{
	const unsigned outputs = static_cast<unsigned>(job->outputs);
	const unsigned blocks = (outputs + GEMV_BLOCK_THREADS - 1) /
	    GEMV_BLOCK_THREADS;

	struct cb_gemv_job launch_job = *job;
	int first = 0;
	void *args[] = { &launch_job, &first };

	for (; first < job->batch.count;) {
		const int count = cb_run_count(job->batch.count, first);
		const dim3 grid(blocks, 1, count);

		const cudaError_t result = cudaLaunchKernel((const void *)gemv_kernel,
		    grid, dim3(GEMV_BLOCK_THREADS), args, 0, job->stream);

		if (result != cudaSuccess)
			return (CUBLAS_STATUS_EXECUTION_FAILED);
		first += count;
	}
	return (CUBLAS_STATUS_SUCCESS);
}
