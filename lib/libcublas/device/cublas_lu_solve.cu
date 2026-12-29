// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <stdint.h>
#include <cuda_runtime.h>

#include "lu_solve_math.h"

enum {
	LU_SOLVE_BLOCK_THREADS = 128,
	LU_SOLVE_GRID_BLOCKS = 65535
};

template<cb_trsm_type Kind>
static __global__ void
lu_solve_kernel(struct cb_lu_solve job, int64_t count)
{
	job.type = Kind;
	const int64_t first = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
	const int64_t stride = (int64_t)gridDim.x * blockDim.x;

	for (int64_t index = first; index < count; index += stride)
		cb_lu_solve_rhs(&job, (int)(index / job.nrhs),
		    (int)(index % job.nrhs));
}

static const void *
lu_solve_kernel_for(enum cb_trsm_type type)
{
	switch (type) {
	case CB_TRSM_F32:
		return ((const void *)lu_solve_kernel<CB_TRSM_F32>);
	case CB_TRSM_F64:
		return ((const void *)lu_solve_kernel<CB_TRSM_F64>);
	case CB_TRSM_C32:
		return ((const void *)lu_solve_kernel<CB_TRSM_C32>);
	case CB_TRSM_C64:
		return ((const void *)lu_solve_kernel<CB_TRSM_C64>);
	default:
		return (nullptr);
	}
}

extern "C" cublasStatus_t
cb_device_lu_solve(const struct cb_lu_solve *job)
{
	const int64_t count = (int64_t)job->batch * job->nrhs;
	const int64_t tiles = (count + LU_SOLVE_BLOCK_THREADS - 1) /
	    LU_SOLVE_BLOCK_THREADS;
	const unsigned blocks = tiles > LU_SOLVE_GRID_BLOCKS ?
	    LU_SOLVE_GRID_BLOCKS : (unsigned)tiles;

	struct cb_lu_solve launch = *job;
	int64_t work = count;
	const void *kernel = lu_solve_kernel_for(job->type);
	void *args[] = {&launch, &work};

	if (kernel == nullptr)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	const cudaError_t status = cudaLaunchKernel(kernel,
	    dim3(blocks), dim3(LU_SOLVE_BLOCK_THREADS), args, 0, job->stream);

	return (status == cudaSuccess ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_EXECUTION_FAILED);
}
