/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * static_main.c - a program that links libcudart_static.a with the link
 * line CMake gives a CUDA project (-lcudart_static -lrt -lpthread -ldl)
 * and names no driver library.  It counts the devices, moves memory through
 * one and says what it found; when the runtime cannot reach the driver it
 * prints the code and the reason and exits 3.
 */
#include <stdio.h>
#include <string.h>

#include <cuda_runtime_api.h>

#define STATIC_ELEMENTS 4
#define STATIC_EXIT_NO_DRIVER 3
#define STATIC_EXIT_WRONG 1

int
main(void)
{
	float host[STATIC_ELEMENTS] = { 1, 2, 3, 4 };
	float back[STATIC_ELEMENTS] = { 0, 0, 0, 0 };
	void *device = NULL;
	int count = -1;
	cudaError_t status;

	status = cudaGetDeviceCount(&count);
	if (status != cudaSuccess) {
		printf("error=%d reason=%s\n", (int)status,
		    cudaNativeLastFailureReason());
		return (STATIC_EXIT_NO_DRIVER);
	}
	if (cudaMalloc(&device, sizeof(host)) != cudaSuccess ||
	    cudaMemcpy(device, host, sizeof(host),
	    cudaMemcpyHostToDevice) != cudaSuccess ||
	    cudaMemcpy(back, device, sizeof(back),
	    cudaMemcpyDeviceToHost) != cudaSuccess ||
	    cudaFree(device) != cudaSuccess) {
		printf("memory=failed reason=%s\n",
		    cudaNativeLastFailureReason());
		return (STATIC_EXIT_WRONG);
	}
	printf("count=%d roundtrip=%d\n", count,
	    memcmp(host, back, sizeof(host)) == 0);
	return (memcmp(host, back, sizeof(host)) == 0 ? 0 : STATIC_EXIT_WRONG);
}
