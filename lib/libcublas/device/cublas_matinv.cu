// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_matinv.h"

enum {
	MATINV_BLOCK_THREADS = 1,  // One serial LU worker shares a block's tile.
	MATINV_GRID_BLOCKS = 65535  // Bound the number of grid-stride blocks.
};

template<typename Element>
static __global__ void
matinv_kernel(struct cb_matinv_job job)
{
	// The greatest per-block workspace is 32x32 complex FP64 values plus
	// 32 pivot indices, for 16,512 bytes. No workspace scales with batch.
	__shared__ Element factor[CB_MATINV_FACTOR_CELLS];
	__shared__ int pivots[CB_MATINV_MAX_ORDER];

	for (size_t member = blockIdx.x; member < (size_t)job.batch;
	    member += gridDim.x)
		cb_matinv_member(&job, member, factor, pivots);
}

static const void *
matinv_kernel_for(cudaDataType_t storage)
{
	switch (storage) {
	case CUDA_R_32F:
		return ((const void *)matinv_kernel<float>);
	case CUDA_R_64F:
		return ((const void *)matinv_kernel<double>);
	case CUDA_C_32F:
		return ((const void *)matinv_kernel<cuComplex>);
	case CUDA_C_64F:
		return ((const void *)matinv_kernel<cuDoubleComplex>);
	default:
		return (nullptr);
	}
}

extern "C" cublasStatus_t
cb_matinv_device(const struct cb_matinv_job *job, cudaStream_t stream)
{
	const unsigned batch = (unsigned)job->batch;
	const unsigned blocks = batch < MATINV_GRID_BLOCKS ? batch : MATINV_GRID_BLOCKS;
	struct cb_matinv_job launch = *job;
	void *args[] = {&launch};
	const cudaError_t status = cudaLaunchKernel(matinv_kernel_for(job->shape.storage),
	    dim3(blocks), dim3(MATINV_BLOCK_THREADS), args, 0, stream);

	return (status == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
