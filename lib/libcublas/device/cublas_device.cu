// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// cublas_device.cu - the device backend of libcublas: the GEMM kernels and
// their launch.  One thread computes one element of C: it reads A and B from
// global memory (plain loads, no shared memory, no asynchronous copies, no
// tensor cores) and accumulates in the validated precision with
// gemm_math.h that the host backend runs too.  A 16 by 16 block covers a
// tile of C; the third grid dimension is the batch.  The kernels are
// compiled by the native toolchain (clang -x cuda with the cuda-native SDK).

#include <stdio.h>

#include <cuda_runtime.h>

#include "cublas_backend.h"
#include "gemm_math.h"

// The edge of the square tile of C one block covers.
#define CB_TILE 16
// The largest value of the y grid dimension: 65535 blocks, so one launch
// covers 65535 * CB_TILE columns.  The x dimension (2^31 - 1 blocks) holds
// every int row count, and the batch (z, 65535) is split by cb_run_count.
#define CB_GRID_Y_MAX 65535

// Load both device factors when this output cell does work on the stream.
static __device__ void
load_device_scales(struct cb_dims *d, const struct cb_device_scales &scales)
{
	if (scales.alpha != NULL) {
		d->alpha = cb_load_scalar(scales.alpha, scales.dtype);
		d->beta = cb_load_scalar(scales.beta, scales.dtype);
	}
}

// A matrix of the batch is the stride away from the first (the strides sa,
// sb and sc are in bytes: the launch has multiplied them by the size of the
// element).
static __global__ void
gemm_strided_kernel(struct cb_dims d, const char *A, const char *B, char *C,
    long long sa, long long sb, long long sc, int first,
    struct cb_device_scales scales)
{
	long long z = (long long)first + blockIdx.z;
	int i = blockIdx.x * CB_TILE + threadIdx.x;
	int j = blockIdx.y * CB_TILE + threadIdx.y;

	if (i < d.m && j < d.n) {
		load_device_scales(&d, scales);
		cb_gemm_cell(&d, A != nullptr ? A + z * sa : nullptr,
		    B != nullptr ? B + z * sb : nullptr, C + z * sc, i, j);
	}
}

// The matrices of the batch are named by arrays of pointers in device memory.
static __global__ void
gemm_pointer_kernel(struct cb_dims d, const void *const *A,
    const void *const *B, void *const *C, int first,
    struct cb_device_scales scales)
{
	int z = first + blockIdx.z;
	int i = blockIdx.x * CB_TILE + threadIdx.x;
	int j = blockIdx.y * CB_TILE + threadIdx.y;

	if (i < d.m && j < d.n) {
		load_device_scales(&d, scales);
		cb_gemm_cell(&d, A[z], B[z], C[z], i, j);
	}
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
		    g->Barr, g->Carr, first, job->device_scales);
	else
		gemm_strided_kernel<<<grid, block, 0, stream>>>(*d,
		    (const char *)g->A, (const char *)g->B, (char *)g->C,
		    g->sa * cb_dtype_size(d->adt), g->sb * cb_dtype_size(d->bdt),
		    g->sc * cb_dtype_size(d->cdt), first, job->device_scales);
}

extern "C" cublasStatus_t
cb_device_gemm(const struct cb_job *job)
{
	const struct cb_gemm *g = job->g;
	struct cb_dims d = cb_job_dims(job);
	long long first;

	if (tiles(d.n) > CB_GRID_Y_MAX) {
		fprintf(stderr, "libcublas: n=%d is more than the %lld columns "
		    "one launch covers\n", d.n, (long long)CB_GRID_Y_MAX * CB_TILE);
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	}
	for (first = 0; first < g->batch; first += CB_RUN_MAX)
		launch_run(job, &d, (int)first, cb_run_count(g->batch, (int)first));
	return (launch_status(cudaGetLastError()));
}
