// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_ger.h"

enum {
	GER_TILE_ROWS = 32,	// A warp walks one contiguous matrix column.
	GER_TILE_COLUMNS = 4,	// Each block covers four column segments.
	GER_GRID_LIMIT = 65535	// Both axes fit the CUDA y-grid limit.
};

static __global__ __launch_bounds__(GER_TILE_ROWS * GER_TILE_COLUMNS) void
ger_kernel(struct cb_ger_job job)
{
	const struct cb_vector_value alpha = job.device_alpha == nullptr ? job.alpha :
	    cb_vector_value_at(job.device_alpha, job.type, 0);

	if (cb_ger_alpha_zero(alpha))
		return;

	const int64_t row_start = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
	const int64_t col_start = (int64_t)blockIdx.y * blockDim.y + threadIdx.y;
	const int64_t row_step = (int64_t)gridDim.x * blockDim.x;
	const int64_t col_step = (int64_t)gridDim.y * blockDim.y;

	for (int64_t col = col_start; col < job.n; col += col_step)
		for (int64_t row = row_start; row < job.m; row += row_step)
			cb_ger_cell(&job, alpha, (int)row, (int)col);
}

static unsigned
ger_grid_size(int count, int tile)
{
	const int tiles = 1 + (count - 1) / tile;

	return (tiles > GER_GRID_LIMIT ? GER_GRID_LIMIT : tiles);
}

extern "C" cublasStatus_t
cb_device_ger(const struct cb_ger_job *job, cudaStream_t stream)
{
	const dim3 grid(ger_grid_size(job->m, GER_TILE_ROWS),
	    ger_grid_size(job->n, GER_TILE_COLUMNS));
	const dim3 block(GER_TILE_ROWS, GER_TILE_COLUMNS);
	struct cb_ger_job launch = *job;
	void *args[] = { &launch };
	const cudaError_t error = cudaLaunchKernel((const void *)ger_kernel,
	    grid, block, args, 0, stream);

	return (error == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
