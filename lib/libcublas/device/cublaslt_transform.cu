// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "../lt/cublaslt_transform.h"

enum {
	TRANSFORM_BLOCK_THREADS = 128,
	TRANSFORM_GRID_CAP = 65535
};

/* The factors are parameters of their own: see matrix_add_math.h. */
static __global__ __launch_bounds__(TRANSFORM_BLOCK_THREADS) void
transform_kernel(struct cb_matrix_add_job job,
    CB_MATRIX_ADD_FACTOR_PARAMETERS)
{
	const size_t plane = job.c.rows * job.c.cols;
	const size_t cells = plane * job.c.batches;
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;

	CB_MATRIX_ADD_FACTOR_LOAD(&job);
	for (size_t i = first; i < cells; i += stride)
		cb_matrix_add_cell_factors(&job, alpha, beta, i % job.c.rows,
		    (i % plane) / job.c.rows, i / plane);
}

extern "C" cublasStatus_t
cblt_transform_device(const struct cb_matrix_add_job *job, cudaStream_t stream)
{
	const size_t cells = job->c.rows * job->c.cols * job->c.batches;
	const size_t blocks = 1 + (cells - 1) / TRANSFORM_BLOCK_THREADS;
	const unsigned grid = blocks > TRANSFORM_GRID_CAP ?
	    (unsigned)TRANSFORM_GRID_CAP : (unsigned)blocks;
	struct cb_matrix_add_job args = *job;
	CB_MATRIX_ADD_FACTOR_ARGUMENTS(&args);

	const cudaError_t error = cudaLaunchKernel((const void *)transform_kernel,
	    dim3(grid), dim3(TRANSFORM_BLOCK_THREADS), argv, 0, stream);

	if (error == cudaErrorNoKernelImageForDevice)
		return (CUBLAS_STATUS_ARCH_MISMATCH);
	return (error == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
