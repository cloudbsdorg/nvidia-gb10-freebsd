// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// kernel.cu - the device half of the CMake project of the nvcc test: one
// kernel and one host function that uses the Runtime API templates.
#include <cuda_runtime.h>

__global__ void
add_one_kernel(int *p)
{
	p[threadIdx.x] += 1;
}

int
cn_add_one(int v)
{
	int *d = nullptr;

	if (cudaMalloc(&d, sizeof(int)) != cudaSuccess)
		return v + 1;
	add_one_kernel<<<1, 1>>>(d);
	cudaFree(d);
	return v + 1;
}
