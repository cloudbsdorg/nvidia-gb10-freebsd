// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "../lt/cublaslt_narrow.h"

// Threads in each one-dimensional block, and a cap for the grid stride.
enum {
	CBLT_NARROW_THREADS = 128,
	CBLT_NARROW_BLOCK_CAP = 65535
};

template<cblt_narrow_input Kind>
static __global__ void
narrow_matmul(struct cblt_narrow_job job)
{
	job.input = Kind;
	/*
	 * POINTER_MODE_DEVICE: read the scalars here, once, and drop the pointers.  Read in the cell they became
	 * "*(p != NULL ? p : &job.alpha)": a load through an address that is chosen between a pointer of the
	 * launch and a field of the parameter, which the native compiler refuses (the address has no one space).
	 */
	if (job.alpha_ptr != NULL)
		job.alpha = *job.alpha_ptr;
	if (job.beta_ptr != NULL)
		job.beta = *job.beta_ptr;
	job.alpha_ptr = job.beta_ptr = NULL;
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;
	for (size_t col = blockIdx.y; col < job.n; col += gridDim.y)
		for (size_t row = first; row < job.m; row += stride)
			cblt_narrow_cell(&job, row, col);
}

static const void *
narrow_kernel(enum cblt_narrow_input input)
{
	switch (input) {
	case CBLT_INPUT_FP4:
		return ((const void *)narrow_matmul<CBLT_INPUT_FP4>);
	case CBLT_INPUT_F16:
		return ((const void *)narrow_matmul<CBLT_INPUT_F16>);
	case CBLT_INPUT_BF16:
		return ((const void *)narrow_matmul<CBLT_INPUT_BF16>);
	default:
		return ((const void *)narrow_matmul<CBLT_INPUT_FP8>);
	}
}

static dim3
narrow_grid(const struct cblt_narrow_job *job)
{
	const size_t blocks = 1 + (job->m - 1) / CBLT_NARROW_THREADS;
	const unsigned int rows = blocks > CBLT_NARROW_BLOCK_CAP ?
	    CBLT_NARROW_BLOCK_CAP : (unsigned int)blocks;
	const unsigned int columns = job->n > CBLT_NARROW_BLOCK_CAP ?
	    CBLT_NARROW_BLOCK_CAP : (unsigned int)job->n;

	return (dim3(rows, columns));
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
	const dim3 grid = narrow_grid(job);
	const void *kernel = narrow_kernel(job->input);
	int device, processors, resident;
	cudaError_t error = cudaGetDevice(&device);

	if (error == cudaSuccess)
		error = cudaDeviceGetAttribute(&processors,
		    cudaDevAttrMultiProcessorCount, device);
	if (error == cudaSuccess)
		error = cudaOccupancyMaxActiveBlocksPerMultiprocessor(&resident,
		    kernel, CBLT_NARROW_THREADS, 0);
	if (error != cudaSuccess)
		return (occupancy_error(error));
	if (resident <= 0 || processors <= 0)
		return (CUBLAS_STATUS_ARCH_MISMATCH);
	*waves = (float)grid.x * (float)grid.y / ((float)resident * processors);
	return (CUBLAS_STATUS_SUCCESS);
}

extern "C" cublasStatus_t
cblt_narrow_device(const struct cblt_narrow_job *job, cudaStream_t stream)
{
	const dim3 grid = narrow_grid(job);

	switch (job->input) {
	case CBLT_INPUT_FP4:
		narrow_matmul<CBLT_INPUT_FP4><<<grid, CBLT_NARROW_THREADS, 0, stream>>>(*job);
		break;
	case CBLT_INPUT_F16:
		narrow_matmul<CBLT_INPUT_F16><<<grid, CBLT_NARROW_THREADS, 0, stream>>>(*job);
		break;
	case CBLT_INPUT_BF16:
		narrow_matmul<CBLT_INPUT_BF16><<<grid, CBLT_NARROW_THREADS, 0, stream>>>(*job);
		break;
	default:
		narrow_matmul<CBLT_INPUT_FP8><<<grid, CBLT_NARROW_THREADS, 0, stream>>>(*job);
		break;
	}
	const cudaError_t error = cudaGetLastError();
	if (error == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (error == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}
