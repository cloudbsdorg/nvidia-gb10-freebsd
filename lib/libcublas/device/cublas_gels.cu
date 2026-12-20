// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <stdint.h>
#include <cuda_runtime.h>

#include "gels_math.h"

enum {
	GELS_BLOCK_THREADS = 128,
	GELS_GRID_BLOCKS = 65535
};

static __global__ void
gels_kernel(struct cb_gels_job job)
{
	const int64_t first = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
	const int64_t stride = (int64_t)gridDim.x * blockDim.x;

	for (int64_t member = first; member < job.batch; member += stride)
		cb_gels_solve(&job, (int)member);
}

extern "C" cublasStatus_t
cb_device_gels(const struct cb_gels_job *job, cudaStream_t stream)
{
	const unsigned tiles = 1 + (job->batch - 1) / GELS_BLOCK_THREADS;
	const unsigned blocks = tiles > GELS_GRID_BLOCKS ? GELS_GRID_BLOCKS :
	    tiles;
	struct cb_gels_job launch = *job;
	void *args[] = {&launch};
	const cudaError_t status = cudaLaunchKernel((const void *)gels_kernel,
	    dim3(blocks), dim3(GELS_BLOCK_THREADS), args, 0, stream);

	return (status == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
