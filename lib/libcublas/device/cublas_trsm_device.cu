// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cuda_runtime.h>

#include "cublas_backend.h"
#include "trmv_math.h"

/* One thread owns the in-place substitutions of one right-hand side. */
static constexpr unsigned TRSM_BLOCK_THREADS = 128;

template<bool PointerArrays>
static __global__ void
trsm_kernel(struct cb_trsm_job job, int first, struct cb_trsm_factor factor,
    struct cb_trsm_members members)
{
	job.batch.pointer_arrays = PointerArrays;
	const unsigned rhs = blockIdx.x * blockDim.x + threadIdx.x;
	const int member = first + static_cast<int>(blockIdx.z);

	if (rhs < static_cast<unsigned>(job.rhs_count))
		cb_trsm_rhs_member(&job, static_cast<int>(rhs), member, factor,
		    members);
}

extern "C" cublasStatus_t
cb_device_trsm(const struct cb_trsm_job *job)
{
	const unsigned rhs = static_cast<unsigned>(job->rhs_count);
	const unsigned blocks = (rhs + TRSM_BLOCK_THREADS - 1) /
	    TRSM_BLOCK_THREADS;

	struct cb_trsm_job launch_job = *job;
	struct cb_trsm_factor factor;
	struct cb_trsm_members members = {
		.a_ptr = job->a,
		.b_ptr = job->b,
		.a_array = job->batch.a_array,
		.b_array = job->batch.b_array
	};
	int first = 0;
	const void *kernel = job->batch.pointer_arrays ?
	    (const void *)trsm_kernel<true> :
	    (const void *)trsm_kernel<false>;
	void *args[] = { &launch_job, &first, &factor, &members };

	trsm_alpha_host(job, job->device_alpha, &factor);
	for (; first < job->batch.count;) {
		const int count = cb_run_count(job->batch.count, first);
		const dim3 grid(blocks, 1, count);

		const cudaError_t result = cudaLaunchKernel(kernel,
		    grid, dim3(TRSM_BLOCK_THREADS), args, 0, job->stream);

		if (result != cudaSuccess)
			return (CUBLAS_STATUS_EXECUTION_FAILED);
		first += count;
	}
	return (CUBLAS_STATUS_SUCCESS);
}

/* One lane writes the vector in the order required by its dependencies. */
static __global__ void
trmv_kernel(struct cb_trsm_job job)
{
	cb_trmv_vector(&job);
}

extern "C" cublasStatus_t
cb_device_trmv(const struct cb_trsm_job *job)
{
	struct cb_trsm_job launch_job = *job;
	void *args[] = { &launch_job };
	const cudaError_t result = cudaLaunchKernel((const void *)trmv_kernel,
	    dim3(1), dim3(1), args, 0, job->stream);

	return (result == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
