/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_stream_vmm_probe.c - two streams, an event dependency and a virtual
 * memory mapping, run through libcuda on one GPU.
 *
 * The kernel is the saxpy kernel of cuda_launch_probe (out[i] = a * in[i] +
 * b over 1M floats), compiled by the same nvptx-compile inside
 * cuModuleLoadData.  Two parts run:
 *
 *  streams  Two streams A and B.  saxpy runs on each (in -> outA on A,
 *           in -> outB on B).  An event is recorded on A and B waits for it
 *           (cuStreamWaitEvent); then a dependent saxpy runs on B that
 *           reads outA (outA -> outC), so a wait that did not hold shows as
 *           a wrong outC.  cuEventSynchronize on the last event,
 *           cuEventElapsedTime from the first to the last (> 0), then every
 *           element of the three outputs is checked.
 *  vmm      cuMemAddressReserve, cuMemCreate, cuMemMap, cuMemSetAccess
 *           (read-write), saxpy writing through the mapped address, the
 *           result read back with cuMemcpyDtoH and checked, then cuMemUnmap,
 *           cuMemRelease and cuMemAddressFree.
 *
 * --launch-only is for a backend that runs no kernel (the fake devices of
 * libcuda): every step up to the synchronize runs, the check of the data
 * does not, and the record says "not-run" with that reason.  It is never a
 * pass.
 *
 * Output: one JSON line per step and a last summary line
 * (schema/cuda-stream-vmm-probe-1.schema.json; times are whole
 * microseconds).  Exit status: PROBE_EXIT_OK every step passed,
 * PROBE_EXIT_STEP_FAILED a step failed, PROBE_EXIT_USAGE a wrong command
 * line.  See cuda_stream_vmm_probe(1).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_stream_vmm_probe.h"

/* the target line of the PTX text below, rewritten to --sm */
#define TARGET_TEXT	"sm_120"

#include "cuda_saxpy_ptx.h"

/* ---- main ----------------------------------------------------------- */

static void
usage(FILE *f)
{
	fputs("usage: cuda_stream_vmm_probe [--compiler PATH] [--sm N]\n"
	    "       [--count N] [--device N] [--launch-only]\n"
	    "       cuda_stream_vmm_probe --help\n"
	    "Runs saxpy on two streams ordered by an event, then through a\n"
	    "mapped virtual memory range, and checks every element.  One JSON\n"
	    "line per step and a summary line.  --compiler (or\n"
	    "CUDA_NATIVE_PTX_COMPILER) names nvptx-compile; --sm is\n"
	    "major*10+minor (default 120); --count is the number of elements\n"
	    "(default 1048576, a multiple of 256); --launch-only is for a\n"
	    "backend that runs no kernel: the data is not checked and the\n"
	    "record says so.  Exit status: 0 all steps passed, 1 a step\n"
	    "failed, 2 a wrong command line.  See cuda_stream_vmm_probe(1).\n",
	    f);
}

#include "cuda_probe_args.h"

/* One option at argv[*i]; *i moves past a value it takes.  0: understood. */
static int
parse_option(int argc, char **argv, int *i)
{
	const char *a = argv[*i];
	const char *v = *i + 1 < argc ? argv[*i + 1] : NULL;

	/* the option keeps its place in argv for the message of the caller */

	if (strcmp(a, "--launch-only") == 0) {
		P.launch_only = 1;
		return (0);
	}
	if (v == NULL)
		return (-1);
	if (strcmp(a, "--compiler") == 0) {
		P.compiler = v;
		return (0);
	}
	if (strcmp(a, "--sm") == 0)
		return (parse_uint(v, SM_MIN, SM_MAX, &P.sm));
	if (strcmp(a, "--device") == 0)
		return (parse_uint(v, 0, DEVICE_MAX, &P.device_index));
	if (strcmp(a, "--count") == 0)
		return (parse_uint(v, BLOCK, COUNT_MAX, &P.count) == 0 &&
		    P.count % BLOCK == 0 ? 0 : -1);
	return (-1);
}

static int
parse_args(int argc, char **argv)
{
	int i;

	P.sm = DEFAULT_SM;
	P.count = DEFAULT_COUNT;
	P.compiler = getenv("CUDA_NATIVE_PTX_COMPILER");
	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--help") == 0) {
			usage(stdout);
			exit(PROBE_EXIT_OK);
		}
		if (parse_option(argc, argv, &i) != 0) {
			fprintf(stderr, "cuda_stream_vmm_probe: bad argument "
			    "'%s'%s%s%s (--sm %u to %u, --device %u to %u, "
			    "--count a multiple of %u from %u to %u)\n",
			    argv[i], i + 1 < argc ? " with the value '" : "",
			    i + 1 < argc ? argv[i + 1] : "",
			    i + 1 < argc ? "'" : " without a value", SM_MIN,
			    SM_MAX, 0u, DEVICE_MAX, BLOCK, BLOCK, COUNT_MAX);
			usage(stderr);
			return (PROBE_EXIT_USAGE);
		}
		if (strcmp(argv[i], "--launch-only") != 0)
			i++;	/* the value of the option */
	}
	return (PROBE_EXIT_OK);
}

/* The PTX text says sm_120; the line is rewritten to the target of this run. */
static int
ptx_for_target(void)
{
	const char *at = strstr(saxpy_ptx, TARGET_TEXT);

	return (at != NULL && snprintf(P.ptx, sizeof(P.ptx), "%.*ssm_%u%s",
	    (int)(at - saxpy_ptx), saxpy_ptx, P.sm, at + strlen(TARGET_TEXT)) <
	    (int)sizeof(P.ptx));
}

int
main(int argc, char **argv)
{
	state s;
	int rc;

	memset(&s, 0, sizeof(s));
	if ((rc = parse_args(argc, argv)) != PROBE_EXIT_OK)
		return (rc);
	if (!ptx_for_target()) {
		fprintf(stderr, "cuda_stream_vmm_probe: the PTX has no target "
		    "line\n");
		return (PROBE_EXIT_USAGE);
	}
	/* libcuda starts the compiler the environment names: ours */
	if (P.compiler != NULL && P.compiler[0] != '\0')
		setenv("CUDA_NATIVE_PTX_COMPILER", P.compiler, 1);
	if (open_device(&s))
		run_parts(&s);
	cleanup(&s);
	finish();
	return (P.failed > 0 ? PROBE_EXIT_STEP_FAILED : PROBE_EXIT_OK);
}
