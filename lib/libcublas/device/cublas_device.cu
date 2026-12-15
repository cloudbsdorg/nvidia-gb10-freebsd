// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cublas_device.cu - the device backend of libcublas: the GEMM kernels and
// their launch.  One thread computes one element of C: it reads A and B from
// global memory (plain loads, no shared memory, no asynchronous copies, no
// tensor cores) and accumulates in a float, with the arithmetic of
// gemm_math.h that the host backend runs too.  A 16 by 16 block covers a
// tile of C; the third grid dimension is the batch.  The kernels are
// compiled by the native toolchain (clang -x cuda with the cuda-native SDK).

#include <cuda_runtime.h>

#include "cublas_backend.h"
#include "gemm_math.h"

// The edge of the square tile of C one block covers.
#define CB_TILE 16
// The largest value of the y grid dimension: 16 bits.  The x dimension is
// limited to 31, the batch (z) is split by cb_run_count.
#define CB_GRID_Y_MAX 65535
#define CB_GRID_X_MAX 2147483647LL

// A matrix of the batch is the stride away from the first (the strides sa,
// sb and sc are in bytes: the launch has multiplied them by the size of the
// element).
static __global__ void
gemm_strided_kernel(struct cb_dims d, const char *A, const char *B, char *C,
    long long sa, long long sb, long long sc, int first)
{
	long long z = (long long)first + blockIdx.z;
	int i = blockIdx.x * CB_TILE + threadIdx.x;
	int j = blockIdx.y * CB_TILE + threadIdx.y;

	if (i < d.m && j < d.n)
		cb_gemm_cell(&d, A + z * sa, B + z * sb, C + z * sc, i, j);
}

// The matrices of the batch are named by arrays of pointers in device memory.
static __global__ void
gemm_pointer_kernel(struct cb_dims d, const void *const *A,
    const void *const *B, void *const *C, int first)
{
	int z = first + blockIdx.z;
	int i = blockIdx.x * CB_TILE + threadIdx.x;
	int j = blockIdx.y * CB_TILE + threadIdx.y;

	if (i < d.m && j < d.n)
		cb_gemm_cell(&d, A[z], B[z], C[z], i, j);
}

static cublasStatus_t
launch_status(cudaError_t error)
{
	if (error == cudaSuccess)
		return (CUBLAS_STATUS_SUCCESS);
	if (error == cudaErrorMemoryAllocation)
		return (CUBLAS_STATUS_ALLOC_FAILED);
	return (CUBLAS_STATUS_EXECUTION_FAILED);
}

// The number of tiles that cover a size, computed without overflow.
static long long
tiles(int size)
{
	return (((long long)size + CB_TILE - 1) / CB_TILE);
}

// One launch over a run of the batch.
static void
launch_run(const struct cb_job *job, const struct cb_dims *d, int first,
    int count)
{
	const struct cb_gemm *g = job->g;
	dim3 block(CB_TILE, CB_TILE);
	dim3 grid((unsigned)tiles(d->m), (unsigned)tiles(d->n), count);
	cudaStream_t stream = (cudaStream_t)job->stream;

	if (g->form == CB_FORM_POINTERS)
		gemm_pointer_kernel<<<grid, block, 0, stream>>>(*d, g->Aarr,
		    g->Barr, g->Carr, first);
	else
		gemm_strided_kernel<<<grid, block, 0, stream>>>(*d,
		    (const char *)g->A, (const char *)g->B, (char *)g->C,
		    g->sa * cb_dtype_size(d->adt), g->sb * cb_dtype_size(d->bdt),
		    g->sc * cb_dtype_size(d->cdt), first);
}

extern "C" cublasStatus_t
cb_device_gemm(const struct cb_job *job)
{
	const struct cb_gemm *g = job->g;
	struct cb_dims d = cb_job_dims(job);
	int first;

	if (tiles(d.m) > CB_GRID_X_MAX || tiles(d.n) > CB_GRID_Y_MAX)
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	for (first = 0; first < g->batch; first += CB_RUN_MAX)
		launch_run(job, &d, first, cb_run_count(g->batch, first));
	return (launch_status(cudaGetLastError()));
}
