// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// pipeline_test.cu - cuda-native toolchain test input (Track #2433): the
// pipeline primitives of <cuda_pipeline.h> in a kernel that stages tiles of
// global memory through shared memory, with the three sizes of the copy, the
// zero fill, the commit and the waits.  The toolchain test greps the PTX for
// the asynchronous copy (sm_80 and later) and for its absence below sm_80.

#include <cuda_pipeline.h>

// isa: pipe4_kernel|cp\.async\.ca\.shared\.global \[%r[0-9]+\], \[%rd[0-9]+\], 4;
// isa: pipe8_kernel|cp\.async\.ca\.shared\.global \[%r[0-9]+\], \[%rd[0-9]+\], 8;
// isa: pipe16_kernel|cp\.async\.ca\.shared\.global \[%r[0-9]+\], \[%rd[0-9]+\], 16;
// isa: pipe16_kernel|cp\.async\.commit_group;
// isa: pipe16_kernel|cp\.async\.wait_group 0;
// isa: pipe16_kernel|cp\.async\.wait_group 1;
// isa: pipe16_kernel|cp\.async\.wait_group 7;
// isa: pipe16_zfill_kernel|cp\.async\.ca\.shared\.global \[%r[0-9]+\], \[%rd[0-9]+\], 16, %r[0-9]+;
// old-isa-no: pipe16_kernel|cp\.async
// old-isa-no: pipe4_kernel|cp\.async
// old-isa-no: pipe8_kernel|cp\.async
// old-isa-no: pipe16_zfill_kernel|cp\.async
// old-isa-no: pipe16_zfill_clamped_kernel|cp\.async
// isa: pipe_badsize_kernel|trap;
// isa-no: pipe_badsize_kernel|cp\.async
// isa: pipe16_zfill_clamped_kernel|cp\.async\.ca\.shared\.global \[%r[0-9]+\], \[%rd[0-9]+\], 16, %r[0-9]+;

extern "C" __global__ void pipe4_kernel(const int *in, int *out)
{
	__shared__ int tile[256];

	__pipeline_memcpy_async(&tile[threadIdx.x], &in[threadIdx.x], 4);
	__pipeline_commit();
	__pipeline_wait_prior(0);
	__syncthreads();
	out[threadIdx.x] = tile[(threadIdx.x + 1) % 256];
}

extern "C" __global__ void pipe8_kernel(const long long *in, long long *out)
{
	__shared__ long long tile[256];

	__pipeline_memcpy_async(&tile[threadIdx.x], &in[threadIdx.x], 8);
	__pipeline_commit();
	__pipeline_wait_prior(0);
	__syncthreads();
	out[threadIdx.x] = tile[(threadIdx.x + 1) % 256];
}

extern "C" __global__ void pipe16_kernel(const int4 *in, int4 *out, int count)
{
	__shared__ int4 tile[2][128];

	__pipeline_memcpy_async(&tile[0][threadIdx.x], &in[threadIdx.x], 16);
	__pipeline_commit();
	for (int i = 1; i < count; i++) {
		__pipeline_memcpy_async(&tile[i & 1][threadIdx.x],
		    &in[i * 128 + threadIdx.x], 16);
		__pipeline_commit();
		__pipeline_wait_prior(1);
		__syncthreads();
		out[(i - 1) * 128 + threadIdx.x] = tile[(i - 1) & 1][threadIdx.x];
		__syncthreads();
	}
	__pipeline_wait_prior(0);
	__pipeline_wait_prior(7);
	__syncthreads();
	out[(count - 1) * 128 + threadIdx.x] = tile[(count - 1) & 1][threadIdx.x];
}

extern "C" __global__ void pipe16_zfill_kernel(const int4 *in, int4 *out, int tail)
{
	__shared__ int4 tile[128];

	__pipeline_memcpy_async(&tile[threadIdx.x], &in[threadIdx.x], 16, tail);
	__pipeline_commit();
	__pipeline_wait_prior(0);
	__syncthreads();
	out[threadIdx.x] = tile[threadIdx.x];
}

// A zero fill above the size is the size: the whole copy is zero.
extern "C" __global__ void pipe16_zfill_clamped_kernel(const int4 *in, int4 *out)
{
	__shared__ int4 tile[128];

	__pipeline_memcpy_async(&tile[threadIdx.x], &in[threadIdx.x], 16, 20);
	__pipeline_commit();
	__pipeline_wait_prior(0);
	__syncthreads();
	out[threadIdx.x] = tile[threadIdx.x];
}

// A size the primitives do not have traps and issues no copy.
extern "C" __global__ void pipe_badsize_kernel(const int *in, int *out)
{
	__shared__ int tile[256];

	__pipeline_memcpy_async(&tile[threadIdx.x], &in[threadIdx.x], 12);
	__syncthreads();
	out[threadIdx.x] = tile[threadIdx.x];
}
