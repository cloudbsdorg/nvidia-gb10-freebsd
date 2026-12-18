// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "../lt/cublaslt_fp8.h"

// Threads in each one-dimensional block, and a cap for the grid stride.
enum {
	CBLT_FP8_THREADS = 128,
	CBLT_FP8_BLOCK_CAP = 65535
};

static __global__ void
fp8_matmul(struct cblt_fp8_job job)
{
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;
	const size_t count = job.m * job.n;

	for (size_t i = first; i < count; i += stride)
		cblt_fp8_cell(&job, i % job.m, i / job.m);
}

extern "C" cublasStatus_t
cblt_fp8_device(const struct cblt_fp8_job *job, cudaStream_t stream)
{
	const size_t count = job->m * job->n;
	const size_t blocks = 1 + (count - 1) / CBLT_FP8_THREADS;
	const unsigned int grid = blocks > CBLT_FP8_BLOCK_CAP ?
	    CBLT_FP8_BLOCK_CAP : (unsigned int)blocks;

	fp8_matmul<<<grid, CBLT_FP8_THREADS, 0, stream>>>(*job);
	const cudaError_t error = cudaGetLastError();
	if (error == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (error == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}
