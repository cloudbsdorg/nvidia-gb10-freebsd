// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <stdint.h>
#include <cuda_runtime.h>

#include "cublas_dgmm.h"

enum {
	DGMM_BLOCK_THREADS = 128,
	DGMM_GRID_BLOCKS = 65535
};

static __global__ void
dgmm_kernel(struct cb_dgmm_job job)
{
	const uint64_t first = (uint64_t)blockIdx.x * blockDim.x + threadIdx.x;
	const uint64_t stride = (uint64_t)gridDim.x * blockDim.x;
	const uint64_t cells = (uint64_t)job.m * job.n;

	for (uint64_t cell = first; cell < cells; cell += stride)
		cb_dgmm_cell(&job, (int)(cell % job.m), (int)(cell / job.m));
}

extern "C" cublasStatus_t
cb_device_dgmm(const struct cb_dgmm_job *job, cudaStream_t stream)
{
	const uint64_t cells = (uint64_t)job->m * job->n;
	const uint64_t tiles = 1 + (cells - 1) / DGMM_BLOCK_THREADS;
	const unsigned blocks = tiles > DGMM_GRID_BLOCKS ? DGMM_GRID_BLOCKS :
	    (unsigned)tiles;
	struct cb_dgmm_job launch = *job;
	void *args[] = {&launch};
	const cudaError_t status = cudaLaunchKernel((const void *)dgmm_kernel,
	    dim3(blocks), dim3(DGMM_BLOCK_THREADS), args, 0, stream);

	return (status == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
