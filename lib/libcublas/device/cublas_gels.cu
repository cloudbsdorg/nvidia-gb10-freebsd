// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <stdint.h>
#include <cuda_runtime.h>

#include "gels_math.h"

enum {
	GELS_BLOCK_THREADS = 128,
	GELS_GRID_BLOCKS = 65535
};

// Specialize the arithmetic so one kernel needs registers for only one type.
template<cudaDataType_t Storage, cb_trsm_type Solve>
static __global__ __launch_bounds__(GELS_BLOCK_THREADS) void
gels_kernel(struct cb_gels_job job)
{
	const int64_t first = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
	const int64_t stride = (int64_t)gridDim.x * blockDim.x;

	job.type = Storage;
	job.solve_type = Solve;
	for (int64_t member = first; member < job.batch; member += stride)
		cb_gels_solve(&job, (int)member);
}

static const void *
gels_kernel_for(cudaDataType_t type)
{
	switch (type) {
	case CUDA_R_32F:
		return ((const void *)gels_kernel<CUDA_R_32F, CB_TRSM_F32>);
	case CUDA_R_64F:
		return ((const void *)gels_kernel<CUDA_R_64F, CB_TRSM_F64>);
	case CUDA_C_32F:
		return ((const void *)gels_kernel<CUDA_C_32F, CB_TRSM_C32>);
	case CUDA_C_64F:
		return ((const void *)gels_kernel<CUDA_C_64F, CB_TRSM_C64>);
	default:
		return (nullptr);
	}
}

extern "C" cublasStatus_t
cb_device_gels(const struct cb_gels_job *job, cudaStream_t stream)
{
	const unsigned tiles = 1 + (job->batch - 1) / GELS_BLOCK_THREADS;
	const unsigned blocks = tiles > GELS_GRID_BLOCKS ? GELS_GRID_BLOCKS :
	    tiles;
	struct cb_gels_job launch = *job;
	void *args[] = {&launch};
	const void *kernel = gels_kernel_for(job->type);

	if (kernel == nullptr)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	const cudaError_t status = cudaLaunchKernel(kernel,
	    dim3(blocks), dim3(GELS_BLOCK_THREADS), args, 0, stream);

	return (status == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
