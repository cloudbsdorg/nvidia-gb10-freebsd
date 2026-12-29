// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>
#include <cublas_v2.h>

#include "lu_factor_math.h"

enum {
	CB_LU_FACTOR_THREADS = 128  // Threads in a one-dimensional block.
};

template<cb_lu_type Kind>
static __global__ void
factor_kernel(struct cb_lu_job job)
{
	job.type = Kind;
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	if (first < (size_t)job.batch)
		cb_lu_member(&job, first);
}

static const void *
factor_kernel_for(enum cb_lu_type type)
{
	switch (type) {
	case CB_LU_FLOAT:
		return ((const void *)factor_kernel<CB_LU_FLOAT>);
	case CB_LU_DOUBLE:
		return ((const void *)factor_kernel<CB_LU_DOUBLE>);
	case CB_LU_COMPLEX:
		return ((const void *)factor_kernel<CB_LU_COMPLEX>);
	case CB_LU_COMPLEX_DOUBLE:
		return ((const void *)factor_kernel<CB_LU_COMPLEX_DOUBLE>);
	default:
		return (nullptr);
	}
}

extern "C" cublasStatus_t
cb_lu_factor_device(const struct cb_lu_job *job, cudaStream_t stream)
{
	const unsigned int blocks = 1 + (job->batch - 1) / CB_LU_FACTOR_THREADS;
	struct cb_lu_job args_job = *job;
	const void *kernel = factor_kernel_for(job->type);
	void *args[] = { &args_job };

	if (kernel == nullptr)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	const cudaError_t result = cudaLaunchKernel(kernel,
	    dim3(blocks), dim3(CB_LU_FACTOR_THREADS), args, 0, stream);

	if (result == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (result == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}
