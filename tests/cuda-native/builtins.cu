// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// builtins.cu - cuda-native toolchain test input (Track #2380): the builtin
// variables, shared memory, a barrier, atomics and a warp shuffle.  It also
// includes the two half-precision headers, the Cooperative Groups headers, the
// pipeline header and nvml.h (Track #2433), so the toolchain suite compiles
// every header of the SDK tree and the "clang includes exactly the headers of
// the tree" check holds.

#include <cooperative_groups.h>
#include <cooperative_groups/reduce.h>
#include <cub/cub.cuh>
#include <cublasLt.h>
#include <cublas_v2.h>
#include <cuda_bf16.h>
#include <cuda_fp16.h>
#include <cuda_fp4.h>
#include <cuda_fp8.h>
#include <cuda_pipeline.h>
#include <library_types.h>
#include <nvml.h>

// Both spellings of noinline: the CUDA keyword and the GNU attribute that
// system headers use.  The test keeps a __noinline__ macro from breaking
// the second.
__noinline__ __device__ float twice(float x)
{
	return 2.0f * x;
}

__attribute__((__noinline__)) __device__ float thrice(float x)
{
	return 3.0f * x;
}

__global__ void builtins_kernel(const float *in, int *icount, float *fsum)
{
	__shared__ float tile[256];
	unsigned int t = threadIdx.x;
	unsigned int g = blockIdx.x * blockDim.x + t;
	float v;

	tile[t % 256] = in[g];
	__syncthreads();
	v = tile[(t + 1) % 256];
	v += __shfl_down_sync(0xffffffffu, v, 16);
	v = twice(v) + thrice(v);
	if (t % warpSize == 0) {
		atomicAdd(icount, (int)gridDim.x);
		atomicAdd(fsum, v);
	}
}
