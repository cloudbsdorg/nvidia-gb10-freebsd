/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * trap_reference.cu - the kernels of scalar_trap, scalar_brkpt and their control (device_math_scalar.c), as a standalone program
 * for NVIDIA's own CUDA.  What error does the launch of each end with under NVIDIA's driver?  Our library reports every device
 * exception as CUDA_ERROR_LAUNCH_FAILED, so a run on a card of ours cannot tell; this one can.  Not run yet.
 *
 * Build:  nvcc -o trap_reference trap_reference.cu
 * Run:    ./trap_reference control; ./trap_reference trap; ./trap_reference brkpt     (three separate runs: the context does not survive an exception)
 * Output: the result of the launch and of the synchronization, by name and number, and the process status (reference_status in
 *         trap_reference.h: 0 when the launch succeeded and the control completed, or the trap/brkpt ended with an error at the
 *         synchronization; 1 otherwise, in particular after a refused launch in any mode).  Paste the output in the note of the exercise.
 *         The status only says an exception was or was not raised; which error it was is the answer, and it is in the output.
 */
#include <cstdio>
#include <cstring>

#include <cuda_runtime.h>

#include "trap_reference.h"

enum { THREADS = 32, CONTROL_MARK = 0x5afe, OUT_WORDS = THREADS + 1 };

/* The same PTX instructions as the exercises, on the same predicated path: lane 0 takes the branch, and in the control the branch holds
 * a store where the trap kernel holds the trap. */
__global__ void
control_kernel(unsigned *out)
{
	out[threadIdx.x] = 0;
	if (threadIdx.x == 0)
		out[THREADS] = CONTROL_MARK;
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
	cudaError_t made, launched, synced, later;
	int is_control;

	if (argc != 2 || (strcmp(argv[1], "control") && strcmp(argv[1], "trap") && strcmp(argv[1], "brkpt"))) {
		fprintf(stderr, "usage: trap_reference control, trap or brkpt (one mode a run)\n");
		return 2;
	}
	is_control = strcmp(argv[1], "control") == 0;
	made = cudaMalloc(&out, OUT_WORDS * sizeof(*out));
	show("cudaMalloc", made);
	if (made != cudaSuccess)
		return REFERENCE_FAILED;
	/* Nothing earlier may be taken for the error of the launch. */
	(void)cudaGetLastError();
	if (is_control)
		control_kernel<<<1, THREADS>>>(out);
	else if (strcmp(argv[1], "trap") == 0)
		trap_kernel<<<1, THREADS>>>(out);
	else
		brkpt_kernel<<<1, THREADS>>>(out);
	launched = cudaGetLastError();
	show("launch", launched);
	if (launched != cudaSuccess) {
		printf("the launch was refused: the kernel did not run, and the synchronization below says nothing about it\n");
		synced = cudaDeviceSynchronize();
		show("synchronization (not a result)", synced);
		return REFERENCE_FAILED;
	}
	synced = cudaDeviceSynchronize();
	show("synchronization", synced);
	later = cudaGetLastError();
	show("cudaGetLastError after the synchronization", later);
	return reference_status(is_control, (int)launched, (int)synced);
}
