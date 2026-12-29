// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_qr.h"

enum {
	CB_QR_THREAD_COUNT = 128,  // Worker lanes per block.
	CB_QR_GRID_LIMIT = 65535  // Bound the resident grid-stride workers.
};

// Specialize the arithmetic so one kernel needs registers for only one type.
template<cudaDataType_t Storage>
static __global__ __launch_bounds__(CB_QR_THREAD_COUNT) void
qr_batched_kernel(struct cb_qr_job job)
{
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;

	job.type = Storage;
	for (size_t member = first; member < (size_t)job.batch; member += stride)
		cb_qr_factor_member(&job, member);
}

static const void *
qr_kernel_for(cudaDataType_t type)
{
	switch (type) {
	case CUDA_R_32F:
		return ((const void *)qr_batched_kernel<CUDA_R_32F>);
	case CUDA_R_64F:
		return ((const void *)qr_batched_kernel<CUDA_R_64F>);
	case CUDA_C_32F:
		return ((const void *)qr_batched_kernel<CUDA_C_32F>);
	case CUDA_C_64F:
		return ((const void *)qr_batched_kernel<CUDA_C_64F>);
	default:
		return (nullptr);
	}
}

extern "C" cublasStatus_t
cb_qr_device(const struct cb_qr_job *job, cudaStream_t stream)
{
	const unsigned blocks = 1 + (job->batch - 1) / CB_QR_THREAD_COUNT;
	const unsigned grid = blocks < CB_QR_GRID_LIMIT ? blocks : CB_QR_GRID_LIMIT;
	struct cb_qr_job request = *job;
	void *args[] = {&request};
	const void *kernel = qr_kernel_for(job->type);

	if (kernel == nullptr)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	const cudaError_t status = cudaLaunchKernel(kernel,
	    dim3(grid), dim3(CB_QR_THREAD_COUNT), args, 0, stream);

	if (status == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (status == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}
