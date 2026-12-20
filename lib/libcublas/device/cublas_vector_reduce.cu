// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>
#include <cublas_v2.h>

#include "vector_reduce_math.h"

static __global__ void
reduce_kernel(struct cb_reduce_job job, void *result)
{
	cb_reduce_cell(&job, result);
}

static cudaError_t
launch(struct cb_reduce_job job, void *result, cudaStream_t stream)
{
	// The reduction's serial fallback writes one scalar per call.
	void *args[] = { &job, &result };

	return (cudaLaunchKernel((const void *)reduce_kernel, dim3(1), dim3(1),
	    args, 0, stream));
}

static cublasStatus_t
launch_result(cudaError_t error)
{
	if (error == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (error == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}

static size_t
result_size(const struct cb_reduce_job *job)
{
	if (cb_reduce_index_result(job))
		return (sizeof(int));
	if (job->extended)
		return (cb_vector_width(job->output));
	return (job->type == CB_REDUCE_DOUBLE ? sizeof(double) : sizeof(float));
}

static cudaError_t
host_result(const struct cb_reduce_job *job, void *result, cudaStream_t stream)
{
	const size_t bytes = result_size(job);
	union cb_reduce_result value;
	void *scratch;
	cudaError_t error = cudaMalloc(&scratch, bytes);

	if (error != cudaSuccess)
		return (error);
	error = launch(*job, scratch, stream);
	if (error == cudaSuccess) {
		error = cudaMemcpyAsync(&value, scratch, bytes,
		    cudaMemcpyDeviceToHost, stream);
		const cudaError_t sync_error = cudaStreamSynchronize(stream);

		if (error == cudaSuccess)
			error = sync_error;
	}
	const cudaError_t release_error = cudaFree(scratch);
	if (error == cudaSuccess)
		error = release_error;
	if (error == cudaSuccess)
		__builtin_memcpy(result, &value, bytes);
	return (error);
}

extern "C" cublasStatus_t
cb_reduce_device(const struct cb_reduce_job *job, void *result,
    cudaStream_t stream, cublasPointerMode_t pointer_mode)
{
	const cudaError_t error = pointer_mode == CUBLAS_POINTER_MODE_DEVICE ?
	    launch(*job, result, stream) : host_result(job, result, stream);

	return (launch_result(error));
}
