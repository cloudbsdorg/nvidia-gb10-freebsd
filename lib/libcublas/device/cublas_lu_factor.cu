// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>
#include <cublas_v2.h>

#include "lu_factor_math.h"

enum {
	CB_LU_FACTOR_THREADS = 128,  // Threads in a one-dimensional block.
	CB_LU_FACTOR_BLOCK_CAP = 65535  // Limit the number of grid-stride workers.
};

static __global__ void
factor_kernel(struct cb_lu_job job)
{
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;

	for (size_t member = first; member < (size_t)job.batch; member += stride)
		cb_lu_member(&job, member);
}

extern "C" cublasStatus_t
cb_lu_factor_device(const struct cb_lu_job *job, cudaStream_t stream)
{
	const unsigned int blocks = 1 + (job->batch - 1) / CB_LU_FACTOR_THREADS;
	const unsigned int grid = blocks > CB_LU_FACTOR_BLOCK_CAP ?
	    CB_LU_FACTOR_BLOCK_CAP : blocks;
	struct cb_lu_job args_job = *job;
	void *args[] = { &args_job };
	const cudaError_t result = cudaLaunchKernel((const void *)factor_kernel,
	    dim3(grid), dim3(CB_LU_FACTOR_THREADS), args, 0, stream);

	if (result == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (result == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}
