/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_launch_probe.c - compile a small PTX kernel with our own compiler,
 * load it through libcuda, launch it and check every element it wrote.
 *
 * This is the main unit of the probe.  The work is in the units beside it:
 * cuda_launch_probe_options.c (the command line), cuda_launch_probe_compile.c
 * (the PTX and the compiler), cuda_launch_probe_launch.c (the driver run),
 * cuda_launch_probe_runtime.c (the runtime run) and cuda_launch_probe_report.c
 * (the records and the summary).  What they share is in
 * cuda_launch_probe_internal.h.
 *
 * The chain it proves, with no Linux layer anywhere:
 *
 *   PTX text --nvptx-compile--> NVPTXIMG --libcuda--> QMD + cb0 --> GPU
 *
 * Two kernels run: "saxpy" (out[i] = a * in[i] + b over 1M floats) and
 * "revblock" (each block of 256 threads reverses its tile through shared
 * memory, around a bar.sync barrier).  Each kernel goes through the
 * driver API (cuInit, cuDeviceGet, cuCtxCreate, cuModuleLoadData,
 * cuModuleGetFunction, cuMemAlloc, cuMemcpyHtoD, cuLaunchKernel,
 * cuCtxSynchronize, cuMemcpyDtoH) and the same saxpy kernel goes through
 * the runtime (cudaMalloc, cudaMemcpy, cudaLaunchKernel) when --cudart is
 * given.
 *
 * Before the driver sees a kernel the probe compiles it itself with the
 * compiler named by --compiler (or CUDA_NATIVE_PTX_COMPILER): a compiler
 * that is missing or that refuses the kernel is a FAIL that names the
 * compiler, never a skipped step.
 *
 * --launch-only is for a backend that runs no kernel (the fake devices of
 * libcuda): every step up to and including the launch runs, the check of
 * the data does not, and the record says "not-run" with that reason.  It is
 * never a pass.
 *
 * Output: "PASS|FAIL|NOTRUN kernel step: detail" lines and a SUMMARY line;
 * --json one document; --jsonl one record per line (cuda_launch_probe(1),
 * schema/cuda-launch-probe-1.schema.json; times are whole microseconds).  Exit status: 0 every step
 * passed, 1 a step failed, 2 a wrong command line.
 */
#include <sys/types.h>
#include <sys/wait.h>

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <cuda.h>
#include <cuda_runtime_api.h>

#include "cuda_launch_probe_internal.h"

/* The state of the run: the main unit defines it. */
struct probe_state P;

int
main(int argc, char **argv)
{
	struct run saxpy = { .name = "saxpy" };
	struct run rev = { .name = "revblock" };
	CUcontext ctx = NULL;
	int rc;

	if ((rc = parse_args(argc, argv)) != 0)
		return (rc);
	if (ptx_prepare() != 0) {
		fprintf(stderr, "cuda_launch_probe: the PTX has no target line\n");
		return (2);
	}
	saxpy.ptx = ptx_saxpy();
	rev.ptx = ptx_revblock();
	/* a compiler that exits before it reads its input is an error to
	 * report, not a signal that ends the probe */
	signal(SIGPIPE, SIG_IGN);
	/* libcuda starts the compiler the environment names: ours */
	if (P.compiler != NULL && P.compiler[0] != '\0')
		setenv("CUDA_NATIVE_PTX_COMPILER", P.compiler, 1);
	if (open_device(&ctx)) {
		run_kernel(&saxpy, "saxpy", 1);
		run_kernel(&rev, "revblock", 0);
		if (P.cudart)
			cudart_run();
		cuCtxDestroy(ctx);
	}
	finish();
	return (P.nfail > 0 || P.nrec == 0 ? 1 : 0);
}
