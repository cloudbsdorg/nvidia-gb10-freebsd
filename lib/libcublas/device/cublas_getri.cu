// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_getri.h"

enum {
	GETRI_BLOCK_THREADS = 128,  // Worker lanes per block.
	GETRI_GRID_BLOCKS = 65535  // Cap the grid-stride worker pool.
};

static __global__ __launch_bounds__(GETRI_BLOCK_THREADS) void
getri_kernel(struct cb_getri_job job)
{
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;

	for (size_t member = first; member < (size_t)job.batch; member += stride)
		cb_getri_member(&job, member);
}

extern "C" cublasStatus_t
cb_getri_device(const struct cb_getri_job *job, cudaStream_t stream)
{
	const unsigned tiles = 1 + (job->batch - 1) / GETRI_BLOCK_THREADS;
	const unsigned blocks = tiles < GETRI_GRID_BLOCKS ? tiles : GETRI_GRID_BLOCKS;
	struct cb_getri_job launch = *job;
	void *args[] = {&launch};
	const cudaError_t status = cudaLaunchKernel((const void *)getri_kernel,
	    dim3(blocks), dim3(GETRI_BLOCK_THREADS), args, 0, stream);

	return (status == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
