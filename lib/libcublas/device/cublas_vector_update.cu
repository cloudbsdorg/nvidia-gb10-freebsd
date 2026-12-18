// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_vector_update.h"

// Each thread writes one output vector element.
constexpr unsigned VECTOR_THREADS = 256;

static __global__ void
update_kernel(struct cb_vector_update job)
{
	unsigned i = blockIdx.x * blockDim.x + threadIdx.x;

	if (i < (unsigned)job.n)
		cb_vector_update_cell(&job, (int)i);
}

extern "C" cublasStatus_t
cb_device_vector_update(const struct cb_vector_update *job, cudaStream_t stream)
{
	const unsigned blocks = ((unsigned)job->n + VECTOR_THREADS - 1) /
	    VECTOR_THREADS;
	struct cb_vector_update launch_job = *job;
	void *args[] = { &launch_job };
	const cudaError_t result = cudaLaunchKernel((const void *)update_kernel,
	    dim3(blocks), dim3(VECTOR_THREADS), args, 0, stream);

	return (result == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
