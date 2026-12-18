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

// One launch over a run of the batch. Use the launch's return value so
// a prior runtime error cannot change this request's status.
static cudaError_t
launch_run(const struct cb_job *job, struct cb_dims d, int first, int count)
{
	const struct cb_gemm *g = job->g;
	dim3 block(CB_TILE, CB_TILE);
	dim3 grid((unsigned)tiles(d.m), (unsigned)tiles(d.n), count);
	struct cb_device_scales scales = job->device_scales;

	if (g->form == CB_FORM_POINTERS) {
		const void *const *a = g->Aarr;
		const void *const *b = g->Barr;
		void *const *c = g->Carr;
		void *args[] = {&d, &a, &b, &c, &first, &scales};

		return (cudaLaunchKernel((const void *)gemm_pointer_kernel,
		    grid, block, args, 0, job->stream));
	}

	const char *a = (const char *)g->A;
	const char *b = (const char *)g->B;
	char *c = (char *)g->C;
	long long sa = g->sa * cb_dtype_size(d.adt);
	long long sb = g->sb * cb_dtype_size(d.bdt);
	long long sc = g->sc * cb_dtype_size(d.cdt);
	void *args[] = {&d, &a, &b, &c, &sa, &sb, &sc, &first, &scales};

	return (cudaLaunchKernel((const void *)gemm_strided_kernel,
	    grid, block, args, 0, job->stream));
}

extern "C" cublasStatus_t
cb_device_gemm(const struct cb_job *job)
{
	const struct cb_gemm *g = job->g;
	struct cb_dims d = cb_job_dims(job);
	long long first;

	if (!cb_device_gemm_columns_fit(d.n)) {
		fprintf(stderr, "libcublas: n=%d is more than the %lld columns "
		    "one launch covers\n", d.n, (long long)CB_GRID_Y_MAX * CB_TILE);
		return (CUBLAS_STATUS_NOT_SUPPORTED);
	}
	for (first = 0; first < g->batch; first += CB_RUN_MAX) {
		cudaError_t status = launch_run(job, d, (int)first,
		    cb_run_count(g->batch, (int)first));

		if (status != cudaSuccess)
			return (launch_status(status));
	}
	return (CUBLAS_STATUS_SUCCESS);
}
