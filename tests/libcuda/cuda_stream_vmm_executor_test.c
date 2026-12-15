/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_stream_vmm_executor_test.c - cuda_stream_vmm_probe with a fake GPU that
 * runs saxpy, so that the checks of the data are reached in both directions.
 *
 * The fake provider of libcuda runs no kernel; a test may install an executor
 * that plays the part of the GPU.  This program links the library sources and
 * the probe, installs an executor that does what the saxpy kernel does
 * (out[i] = a * in[i] + b, through the memory API of libcuda), and runs the
 * probe's own main.  So the probe's calls, its verifier and its output are
 * the ones of the real run; only the device is the host.
 *
 * The environment variable SVP_EXECUTOR_MODE chooses what the fake GPU does:
 *   saxpy    every element right: every check of the data must pass;
 *   corrupt  element CORRUPT_INDEX of every output is wrong: every check
 *            must fail and say "1 of N elements wrong";
 *   badptx   the module text is not PTX: the load must fail as a step, the
 *            two parts must not run and the cleanup must still say it
 *            released everything;
 *   target   no device is opened: the target line of the PTX that the probe
 *            loads must follow --sm (sm_80 for 80, sm_120 by default).
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_saxpy_ptx.h"

/* the element the corrupt mode spoils, and what it writes there */
#define CORRUPT_INDEX	7u
#define CORRUPT_VALUE	(-12345.0f)

static int corrupt;

static CUresult
saxpy_executor(const cuda_launch_request *r, void *user)
{
	const char *params = r->params;
	uint64_t out, in;
	float a, b, *x, *z;
	uint32_t n, i;
	CUresult result;

	(void)user;
	memcpy(&out, params + SAXPY_PARAM_OUT, sizeof(out));
	memcpy(&in, params + SAXPY_PARAM_IN, sizeof(in));
	memcpy(&a, params + SAXPY_PARAM_A, sizeof(a));
	memcpy(&b, params + SAXPY_PARAM_B, sizeof(b));
	memcpy(&n, params + SAXPY_PARAM_N, sizeof(n));
	x = malloc((size_t)n * sizeof(float));
	z = malloc((size_t)n * sizeof(float));
	if (x == NULL || z == NULL) {
		free(x);
		free(z);
		return (CUDA_ERROR_LAUNCH_FAILED);
	}
	result = cuMemcpyDtoH(x, in, (size_t)n * sizeof(float));
	if (result == CUDA_SUCCESS) {
		for (i = 0; i < n; i++)
			z[i] = fmaf(a, x[i], b);
		if (corrupt && n > CORRUPT_INDEX)
			z[CORRUPT_INDEX] = CORRUPT_VALUE;
		result = cuMemcpyHtoD(out, z, (size_t)n * sizeof(float));
	}
	free(x);
	free(z);
	return (result);
}

/* the probe's own main, under another name */
#define main probe_main
#include "cuda_stream_vmm_probe.c"
#undef main

/* The target line of the PTX follows --sm: the default and 80. */
static int
target_mode(void)
{
	char *plain[] = { "probe", NULL };
	char *eighty[] = { "probe", "--sm", "80", NULL };

	if (parse_args(1, plain) != PROBE_EXIT_OK || !ptx_for_target() ||
	    strstr(P.ptx, ".target sm_120\n") == NULL)
		return (PROBE_EXIT_STEP_FAILED);
	if (parse_args(3, eighty) != PROBE_EXIT_OK || !ptx_for_target() ||
	    strstr(P.ptx, ".target sm_80\n") == NULL ||
	    strstr(P.ptx, ".target sm_120") != NULL)
		return (PROBE_EXIT_STEP_FAILED);
	return (PROBE_EXIT_OK);
}

/* A module that is not PTX: the load fails as a step and nothing runs. */
static int
badptx_mode(int argc, char **argv)
{
	state s;

	memset(&s, 0, sizeof(s));
	if (parse_args(argc, argv) != PROBE_EXIT_OK || !ptx_for_target())
		return (PROBE_EXIT_USAGE);
	snprintf(P.ptx, sizeof(P.ptx), "%s", "this is not PTX\n");
	if (open_device(&s))
		run_parts(&s);
	cleanup(&s);
	finish();
	return (P.failed > 0 ? PROBE_EXIT_STEP_FAILED : PROBE_EXIT_OK);
}

int
main(int argc, char **argv)
{
	const char *mode = getenv("SVP_EXECUTOR_MODE");

	if (mode == NULL)
		return (PROBE_EXIT_USAGE);
	if (strcmp(mode, "target") == 0)
		return (target_mode());
	if (strcmp(mode, "badptx") == 0)
		return (badptx_mode(argc, argv));
	if (strcmp(mode, "saxpy") != 0 && strcmp(mode, "corrupt") != 0)
		return (PROBE_EXIT_USAGE);
	corrupt = strcmp(mode, "corrupt") == 0;
	cuda_fake_set_executor(saxpy_executor, NULL);
	return (probe_main(argc, argv));
}
