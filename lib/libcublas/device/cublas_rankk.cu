// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_rankk.h"

enum {
	RANKK_THREADS = 128,  // Process contiguous output rows.
	RANKK_GRID_LIMIT = 65535  // Cap grid-stride workers.
};

static __global__ __launch_bounds__(RANKK_THREADS) void
rankk_kernel(struct cb_rankk_job job)
{
	const size_t count = (size_t)job.n * job.n;
	const size_t begin = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t step = (size_t)gridDim.x * blockDim.x;
	const cudaDataType_t scales = cb_rankk_scale_type(&job);
	const struct cb_vector_value alpha = job.device_alpha == nullptr ? job.alpha :
	    cb_vector_value_at(job.device_alpha, scales, 0);
	const struct cb_vector_value beta = job.device_beta == nullptr ? job.beta :
	    cb_vector_value_at(job.device_beta, scales, 0);

	for (size_t cell = begin; cell < count; cell += step) {
		const int row = cell % job.n;
		const int col = cell / job.n;

		if (cb_rankk_stores(job.uplo, row, col))
			cb_rankk_cell(&job, alpha, beta, row, col);
	}
}

extern "C" cublasStatus_t
cb_device_rankk(const struct cb_rankk_job *job, cudaStream_t stream)
{
	const size_t count = (size_t)job->n * job->n;
	const size_t blocks = 1 + (count - 1) / RANKK_THREADS;
	const unsigned grid = blocks <= RANKK_GRID_LIMIT ?
	    (unsigned)blocks : RANKK_GRID_LIMIT;
	struct cb_rankk_job args = *job;
	void *argv[] = { &args };
	const cudaError_t error = cudaLaunchKernel((const void *)rankk_kernel,
	    dim3(grid), dim3(RANKK_THREADS), argv, 0, stream);

	return (error == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
