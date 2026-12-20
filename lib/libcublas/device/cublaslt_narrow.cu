// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "../lt/cublaslt_narrow.h"

// Threads in each one-dimensional block, and a cap for the grid stride.
enum {
	CBLT_NARROW_THREADS = 128,
	CBLT_NARROW_BLOCK_CAP = 65535
};

template<cblt_narrow_input Kind>
static __global__ void
narrow_matmul(struct cblt_narrow_job job)
{
	job.input = Kind;
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;
	for (size_t col = blockIdx.y; col < job.n; col += gridDim.y)
		for (size_t row = first; row < job.m; row += stride)
			cblt_narrow_cell(&job, row, col);
}

extern "C" cublasStatus_t
cblt_narrow_device(const struct cblt_narrow_job *job, cudaStream_t stream)
{
	const size_t count = job->m;
	const size_t blocks = 1 + (count - 1) / CBLT_NARROW_THREADS;
	const unsigned int rows = blocks > CBLT_NARROW_BLOCK_CAP ?
	    CBLT_NARROW_BLOCK_CAP : (unsigned int)blocks;

	const unsigned int columns = job->n > CBLT_NARROW_BLOCK_CAP ?
	    CBLT_NARROW_BLOCK_CAP : (unsigned int)job->n;
	const dim3 grid(rows, columns);

	if (job->input == CBLT_INPUT_FP4)
		narrow_matmul<CBLT_INPUT_FP4><<<grid, CBLT_NARROW_THREADS, 0, stream>>>(*job);
	else
		narrow_matmul<CBLT_INPUT_FP8><<<grid, CBLT_NARROW_THREADS, 0, stream>>>(*job);
	const cudaError_t error = cudaGetLastError();
	if (error == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (error == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}
