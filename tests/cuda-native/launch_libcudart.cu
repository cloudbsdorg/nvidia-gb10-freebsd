// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// launch_libcudart.cu - the registration contract of clang's CUDA mode,
// against the native runtime in lib/libcudart.  The program is compiled by
// clang -x cuda with this SDK as its CUDA path and --cuda-include-ptx, so
// the fat binary carries the PTX of the kernel.  The device code is
// offloaded to PTX; the fake provider of libcuda runs none of it.  The host
// side registers the fat binary and the kernel, looks the kernel up by its
// host stub, moves memory through the device, and launches the kernel on
// both paths: the <<<>>> form and cudaLaunchKernel.  The runtime loads the
// PTX as a module and calls cuLaunchKernel; both launches must succeed.

#include <stdio.h>

#include <cuda_runtime.h>

__global__ void vadd(const float *a, const float *b, float *c, int n)
{
	int i = blockIdx.x * blockDim.x + threadIdx.x;

	if (i < n)
		c[i] = a[i] + b[i];
}

int main(void)
{
	float host_a[4] = { 1, 2, 3, 4 }, host_b[4] = { 5, 6, 7, 8 };
	float host_c[4] = { 0, 0, 0, 0 }, back[4] = { 0, 0, 0, 0 };
	float *a = NULL, *b = NULL, *c = NULL;
	int n = 4;
	char name[256];
	cudaError_t status, memory, lastly;
	int found;

	memory = cudaMalloc((void **)&a, sizeof(host_a));
	if (memory == cudaSuccess)
		memory = cudaMalloc((void **)&b, sizeof(host_b));
	if (memory == cudaSuccess)
		memory = cudaMalloc((void **)&c, sizeof(host_c));
	if (memory == cudaSuccess)
		memory = cudaMemcpy(a, host_a, sizeof(host_a),
		    cudaMemcpyHostToDevice);
	if (memory == cudaSuccess)
		memory = cudaMemcpy(b, host_b, sizeof(host_b),
		    cudaMemcpyHostToDevice);
	if (memory == cudaSuccess)
		memory = cudaMemset(c, 0, sizeof(host_c));
	if (memory == cudaSuccess)
		memory = cudaMemcpy(back, a, sizeof(back),
		    cudaMemcpyDeviceToHost);

	/* The <<<>>> path: clang pushes the configuration, the host stub pops
	 * it and launches. */
	vadd<<<1, 4>>>(a, b, c, n);
	lastly = cudaGetLastError();

	/* The direct path: the same launch, named by the host stub. */
	{
		const float *ca = a, *cb = b;
		void *args[] = { &ca, &cb, &c, &n };

		status = cudaLaunchKernel((const void *)vadd, dim3(1), dim3(4),
		    args, 0, 0);
	}
	if (cudaDeviceSynchronize() != cudaSuccess)
		status = cudaErrorUnknown;

	/* The registration contract: the fat binary registered its kernel and
	 * the kernel is found by the host stub a launch names. */
	found = cudaNativeKernelHostStub((const void *)vadd, name, sizeof(name));
	printf("kernels=%u\n", cudaNativeKernelCount());
	printf("found=%d\n", found);
	printf("name=%s\n", found == 1 ? name : "");
	printf("memory=%d\n", (int)memory);
	printf("roundtrip=%d\n", back[0] == 1 && back[3] == 4);
	printf("launch=%d\n", (int)status);
	printf("chevron=%d\n", (int)lastly);
	(void)cudaFree(a);
	(void)cudaFree(b);
	(void)cudaFree((void *)c);
	return (status == cudaSuccess && lastly == cudaSuccess &&
	    memory == cudaSuccess ? 0 : 1);
}
