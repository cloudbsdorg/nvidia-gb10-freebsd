// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// probe_runtime_templates.cu - the C++ templates of cuda_runtime.h: the
// typed forms of the Runtime API that ggml, PyTorch and CMake's compiler
// probe call (Track #2433).  The file is compiled on the host only.
#include <cuda_runtime.h>

__global__ void probe_kernel(int *p)
{
	p[0] = 1;
}

__constant__ int probe_symbol[4];

int
probe(void)
{
	int *dev = nullptr;
	float *fdev = nullptr;
	char *host = nullptr;
	int host_data[4] = { 0 };
	int min_grid = 0, block = 0, blocks = 0;
	cudaFuncAttributes attr;
	void *addr = nullptr;
	cudaError_t e;

	e = cudaMalloc(&dev, 4 * sizeof(int));
	e = cudaMalloc(&fdev, 4 * sizeof(float));
	e = cudaMallocHost(&host, 64);
	e = cudaFuncGetAttributes(&attr, probe_kernel);
	e = cudaFuncSetAttribute(probe_kernel,
	    cudaFuncAttributeMaxDynamicSharedMemorySize, 1024);
	e = cudaOccupancyMaxPotentialBlockSize(&min_grid, &block, probe_kernel, 0, 0);
	e = cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, probe_kernel, 128, 0);
	e = cudaMemcpyToSymbol(probe_symbol, host_data, sizeof(host_data));
	e = cudaMemcpyFromSymbol(host_data, probe_symbol, sizeof(host_data));
	e = cudaGetSymbolAddress(&addr, probe_symbol);
	void *args[1] = { &dev };
	e = cudaLaunchKernel(probe_kernel, dim3(1), dim3(1), args, 0, nullptr);
	e = cudaLaunchCooperativeKernel(probe_kernel, dim3(1), dim3(1), args, 0, nullptr);
	return (int)e;
}
