// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_geam.h"

enum { GEAM_THREADS = 128, GEAM_GRID_LIMIT = 65535 };

/* The factors are parameters of their own: see matrix_add_math.h. */
static __global__ __launch_bounds__(GEAM_THREADS) void
geam_kernel(struct cb_matrix_add_job job, CB_MATRIX_ADD_FACTOR_PARAMETERS)
{
	const size_t cells = job.c.rows * job.c.cols;
	const size_t start = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;

	CB_MATRIX_ADD_FACTOR_LOAD(&job);
	for (size_t i = start; i < cells; i += stride)
		cb_matrix_add_cell_factors(&job, alpha, beta, i % job.c.rows,
		    i / job.c.rows, 0);
}

extern "C" cublasStatus_t
cb_device_geam(const struct cb_matrix_add_job *job, cudaStream_t stream)
{
	const size_t cells = job->c.rows * job->c.cols;
	const size_t blocks = 1 + (cells - 1) / GEAM_THREADS;
	const unsigned grid = blocks > GEAM_GRID_LIMIT ?
	    (unsigned)GEAM_GRID_LIMIT : (unsigned)blocks;
	struct cb_matrix_add_job args = *job;
	CB_MATRIX_ADD_FACTOR_ARGUMENTS(&args);

	const cudaError_t error = cudaLaunchKernel((const void *)geam_kernel,
	    dim3(grid), dim3(GEAM_THREADS), argv, 0, stream);

	return (error == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
