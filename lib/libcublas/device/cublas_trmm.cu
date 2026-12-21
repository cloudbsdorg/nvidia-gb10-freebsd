// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <stdint.h>
#include <cuda_runtime.h>

#include "cublas_trmm.h"

enum {
	TRMM_BLOCK_THREADS = 128,
	TRMM_GRID_BLOCKS = 65535
};

static __device__ struct cb_vector_value
trmm_alpha(const struct cb_trmm_job *job)
{
	if (job->alpha.device == NULL)
		return (job->alpha.host);
	return (cb_vector_value_at(job->alpha.device, job->type, 0));
}

static __global__ void
trmm_separate_kernel(struct cb_trmm_job job)
{
	const uint64_t first = (uint64_t)blockIdx.x * blockDim.x + threadIdx.x;
	const uint64_t stride = (uint64_t)gridDim.x * blockDim.x;
	const uint64_t cells = (uint64_t)job.m * job.n;
	const struct cb_vector_value alpha = trmm_alpha(&job);

	for (uint64_t cell = first; cell < cells; cell += stride)
		cb_trmm_cell(&job, alpha, (int)(cell % job.m), (int)(cell / job.m));
}

static __global__ void
trmm_in_place_kernel(struct cb_trmm_job job)
{
	const uint64_t first = (uint64_t)blockIdx.x * blockDim.x + threadIdx.x;
	const uint64_t stride = (uint64_t)gridDim.x * blockDim.x;
	const uint64_t lines = cb_trmm_independent_count(&job);
	const struct cb_vector_value alpha = trmm_alpha(&job);

	for (uint64_t line = first; line < lines; line += stride)
		cb_trmm_line(&job, alpha, (int)line);
}

extern "C" cublasStatus_t
cb_device_trmm(const struct cb_trmm_job *job, cudaStream_t stream)
{
	const bool in_place = job->b == job->c;
	const uint64_t count = in_place ? (uint64_t)cb_trmm_independent_count(job) :
	    (uint64_t)job->m * job->n;
	const uint64_t tiles = 1 + (count - 1) / TRMM_BLOCK_THREADS;
	const unsigned blocks = tiles > TRMM_GRID_BLOCKS ? TRMM_GRID_BLOCKS :
	    (unsigned)tiles;
	const void *kernel = in_place ? (const void *)trmm_in_place_kernel :
	    (const void *)trmm_separate_kernel;
	struct cb_trmm_job launch = *job;
	void *args[] = {&launch};
	const cudaError_t status = cudaLaunchKernel(kernel, dim3(blocks),
	    dim3(TRMM_BLOCK_THREADS), args, 0, stream);

	return (status == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
