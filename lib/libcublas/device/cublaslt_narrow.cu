// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "../lt/cublaslt_narrow.h"

// Threads in each one-dimensional block, and a cap for the grid stride.
enum {
	CBLT_NARROW_THREADS = 128,
	CBLT_NARROW_BLOCK_CAP = 65535
};

static __global__ void
narrow_matmul(struct cblt_narrow_job job)
{
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;
	const size_t count = job.m * job.n;

	for (size_t i = first; i < count; i += stride)
		cblt_narrow_cell(&job, i % job.m, i / job.m);
}

static unsigned int
narrow_grid_blocks(const struct cblt_narrow_job *job)
{
	const size_t count = job->m * job->n;
	const size_t blocks = 1 + (count - 1) / CBLT_NARROW_THREADS;

	return (blocks > CBLT_NARROW_BLOCK_CAP ? CBLT_NARROW_BLOCK_CAP :
	    (unsigned int)blocks);
}

static cublasStatus_t
occupancy_error(cudaError_t error)
{
	switch (error) {
	case cudaErrorNoDevice:
	case cudaErrorInvalidDevice:
	case cudaErrorNoKernelImageForDevice:
	case cudaErrorInvalidDeviceFunction:
		return (CUBLAS_STATUS_ARCH_MISMATCH);
	case cudaErrorMemoryAllocation:
		return (CUBLAS_STATUS_ALLOC_FAILED);
	case cudaErrorNotSupported:
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	default:
		return (CUBLAS_STATUS_EXECUTION_FAILED);
	}
}

extern "C" cublasStatus_t
cblt_narrow_device_waves(const struct cblt_narrow_job *job, float *waves)
{
	int device, processors, resident;
	cudaError_t error = cudaGetDevice(&device);

	if (error == cudaSuccess)
		error = cudaDeviceGetAttribute(&processors,
		    cudaDevAttrMultiProcessorCount, device);
	if (error == cudaSuccess)
		error = cudaOccupancyMaxActiveBlocksPerMultiprocessor(&resident,
		    narrow_matmul, CBLT_NARROW_THREADS, 0);
	if (error != cudaSuccess)
		return (occupancy_error(error));
	if (resident <= 0 || processors <= 0)
		return (CUBLAS_STATUS_ARCH_MISMATCH);
	*waves = (float)narrow_grid_blocks(job) / ((float)resident * processors);
	return (CUBLAS_STATUS_SUCCESS);
}

extern "C" cublasStatus_t
cblt_narrow_device(const struct cblt_narrow_job *job, cudaStream_t stream)
{
	const unsigned int grid = narrow_grid_blocks(job);

	narrow_matmul<<<grid, CBLT_NARROW_THREADS, 0, stream>>>(*job);
	const cudaError_t error = cudaGetLastError();
	if (error == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (error == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}
