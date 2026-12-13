// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// launch_main.cu - link and run against the native libcudart.  The vector
// add runs through the real runtime end to end: the buffers are device
// memory, the data goes in and comes back, and the kernel is launched both
// ways (the <<<>>> form, clang's push/pop path, and the direct call).  On
// the fake provider the kernel runs no device code, so the program claims
// no result of the kernel: it prints what the runtime answered, and exits 1
// unless every answer is cudaSuccess.  Compile with --cuda-include-ptx so
// the fat binary carries the PTX the driver loads.

#include <stdio.h>

__global__ void vadd(const float *a, const float *b, float *c, int n)
{
	int i = blockIdx.x * blockDim.x + threadIdx.x;

	if (i < n)
		c[i] = a[i] + b[i];
}

int main(void)
{
	const int n = 4;
	float host_a[4] = { 1, 2, 3, 4 }, host_b[4] = { 5, 6, 7, 8 };
	float back[4] = { 0, 0, 0, 0 };
	float *a = NULL, *b = NULL, *sum = NULL;
	cudaError_t memory, chevron, status;

	memory = cudaMalloc((void **)&a, sizeof(host_a));
	if (memory == cudaSuccess)
		memory = cudaMalloc((void **)&b, sizeof(host_b));
	if (memory == cudaSuccess)
		memory = cudaMalloc((void **)&sum, sizeof(host_a));
	if (memory == cudaSuccess)
		memory = cudaMemcpy(a, host_a, sizeof(host_a), cudaMemcpyHostToDevice);
	if (memory == cudaSuccess)
		memory = cudaMemcpy(b, host_b, sizeof(host_b), cudaMemcpyHostToDevice);
	if (memory == cudaSuccess)
		memory = cudaMemset(sum, 0, sizeof(host_a));

	vadd<<<1, 32>>>(a, b, sum, n);
	chevron = cudaGetLastError();
	{
		const float *ca = a, *cb = b;
		void *args[] = { &ca, &cb, &sum, (void *)&n };

		status = cudaLaunchKernel((const void *)vadd, dim3(1), dim3(32), args,
		    0, 0);
	}
	if (cudaDeviceSynchronize() != cudaSuccess)
		status = cudaErrorUnknown;
	if (memory == cudaSuccess)
		memory = cudaMemcpy(back, a, sizeof(back), cudaMemcpyDeviceToHost);
	printf("memory=%d\n", (int)memory);
	printf("roundtrip=%d\n", back[0] == 1 && back[3] == 4);
	printf("chevron=%d\n", (int)chevron);
	printf("launch=%d\n", (int)status);
	(void)cudaFree(a);
	(void)cudaFree(b);
	(void)cudaFree(sum);
	return (memory == cudaSuccess && chevron == cudaSuccess &&
	    status == cudaSuccess ? 0 : 1);
}
