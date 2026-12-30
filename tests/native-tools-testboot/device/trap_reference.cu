/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * trap_reference.cu - the kernels of scalar_trap, scalar_brkpt and their control (device_math_scalar.c), as a standalone program
 * for NVIDIA's own CUDA.  What error does the launch of each end with under NVIDIA's driver?  Our library reports every device
 * exception as CUDA_ERROR_LAUNCH_FAILED, so a run on a card of ours cannot tell; this one can.  Not run yet.
 *
 * Build:  nvcc -o trap_reference trap_reference.cu
 * Run:    ./trap_reference control | trap | brkpt     (one process for each: the context does not survive an exception)
 * Output: the result of the launch and of the synchronization, by name and number, and the process status 0 when the control
 *         completes or the trap/brkpt ended with an error, 1 otherwise.  Paste the output in the note of the exercise.
 */
#include <cstdio>
#include <cstring>

#include <cuda_runtime.h>

enum { THREADS = 32 };

/* The same PTX instructions as the exercises, in lane 0 for trap as the exercise does it. */
__global__ void
control_kernel(unsigned *out)
{
	out[threadIdx.x] = 0;
}

__global__ void
trap_kernel(unsigned *out)
{
	out[threadIdx.x] = 0;
	if (threadIdx.x == 0)
		asm volatile("trap;");
}

__global__ void
brkpt_kernel(unsigned *out)
{
	out[threadIdx.x] = 0;
	asm volatile("brkpt;");
}

static void
show(const char *what, cudaError_t error)
{
	printf("%s: %d %s (%s)\n", what, (int)error, cudaGetErrorName(error), cudaGetErrorString(error));
}

int
main(int argc, char **argv)
{
	unsigned *out = NULL;
	cudaError_t made, launched, synced;
	int is_control;

	if (argc != 2 || (strcmp(argv[1], "control") && strcmp(argv[1], "trap") && strcmp(argv[1], "brkpt"))) {
		fprintf(stderr, "usage: trap_reference control|trap|brkpt\n");
		return 2;
	}
	is_control = strcmp(argv[1], "control") == 0;
	made = cudaMalloc(&out, THREADS * sizeof(*out));
	show("cudaMalloc", made);
	if (made != cudaSuccess)
		return 1;
	if (is_control)
		control_kernel<<<1, THREADS>>>(out);
	else if (strcmp(argv[1], "trap") == 0)
		trap_kernel<<<1, THREADS>>>(out);
	else
		brkpt_kernel<<<1, THREADS>>>(out);
	launched = cudaGetLastError();
	show("launch", launched);
	synced = cudaDeviceSynchronize();
	show("synchronization", synced);
	return is_control ? synced != cudaSuccess : (launched != cudaSuccess || synced == cudaSuccess);
}
