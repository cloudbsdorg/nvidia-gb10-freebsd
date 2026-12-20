// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "../lt/cublaslt_transform.h"

enum {
	TRANSFORM_BLOCK_THREADS = 128,
	TRANSFORM_GRID_CAP = 65535
};

static __global__ void
transform_kernel(struct cblt_transform_job job)
{
	const size_t plane = job.c.rows * job.c.cols;
	const size_t cells = plane * job.c.batches;
	const size_t first = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
	const size_t stride = (size_t)gridDim.x * blockDim.x;

	for (size_t i = first; i < cells; i += stride)
		cblt_transform_cell(&job, i % job.c.rows,
		    (i % plane) / job.c.rows, i / plane);
}

extern "C" cublasStatus_t
cblt_transform_device(const struct cblt_transform_job *job, cudaStream_t stream)
{
	const size_t cells = job->c.rows * job->c.cols * job->c.batches;
	const size_t blocks = 1 + (cells - 1) / TRANSFORM_BLOCK_THREADS;
	const unsigned grid = blocks > TRANSFORM_GRID_CAP ?
	    (unsigned)TRANSFORM_GRID_CAP : (unsigned)blocks;
	struct cblt_transform_job args = *job;
	void *argv[] = { &args };

	const cudaError_t error = cudaLaunchKernel((const void *)transform_kernel,
	    dim3(grid), dim3(TRANSFORM_BLOCK_THREADS), argv, 0, stream);

	if (error == cudaErrorNoKernelImageForDevice)
		return (CUBLAS_STATUS_ARCH_MISMATCH);
	return (error == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}

extern "C" cublasStatus_t
cblt_transform_read_device_scalar(const void *address, cudaDataType_t type,
    cudaStream_t stream, struct cb_vector_value *result)
{
	union {
		float f32;
		double f64;
		struct cb_vector_pair_f32 c32;
		struct cb_vector_value c64;
	} storage;
	const size_t bytes = cb_vector_width(type);

	/* An omitted operand requires a zero factor. Only that case needs
	 * the value on the host before submission. */
	if (cudaMemcpyAsync(&storage, address, bytes, cudaMemcpyDeviceToHost,
	    stream) != cudaSuccess || cudaStreamSynchronize(stream) != cudaSuccess)
		return (CUBLAS_STATUS_EXECUTION_FAILED);
	*result = cb_vector_value_at(&storage, type, 0);
	return (CUBLAS_STATUS_SUCCESS);
}
