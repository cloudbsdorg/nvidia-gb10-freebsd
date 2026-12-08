/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_launch_probe_options.c - the command line of the launch probe.
 *
 * The options are the ones of cuda_launch_probe(1): --json, --jsonl,
 * --compiler PATH, --sm N, --count N, --device N, --launch-only,
 * --timeout MS and --cudart [LIBRARY].  A wrong command line is refused
 * with the usage on standard error and the exit status 2; --help prints
 * the usage on standard output and exits 0.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_launch_probe_internal.h"

static void
usage(FILE *f)
{
	fputs("usage: cuda_launch_probe [--json | --jsonl] [--compiler PATH]\n"
	    "       [--sm N] [--count N] [--device N] [--launch-only]\n"
	    "       [--timeout MS]\n"
	    "       [--cudart [LIBRARY]]\n"
	    "       cuda_launch_probe --help\n"
	    "Compiles a saxpy kernel and a shared-memory kernel with the PTX\n"
	    "compiler, loads and launches them through libcuda and checks\n"
	    "every element they wrote.  --compiler (or\n"
	    "CUDA_NATIVE_PTX_COMPILER) names the nvptx-compile program; --sm\n"
	    "is major*10+minor (default 120) and the .target of the PTX;\n"
	    "--timeout is the most the compiler may take in milliseconds\n"
	    "(default 60000); --count is the number of\n"
	    "elements (default 1048576, a multiple of 256); --launch-only is\n"
	    "for a backend that runs no kernel: the data is not checked and\n"
	    "the record says so; --cudart also runs saxpy through the\n"
	    "runtime (LIBRARY defaults to libcudart-native.so.13).  Exit status: 0 all steps passed, 1 a step failed,\n"
	    "2 a wrong command line.  See cuda_launch_probe(1).\n", f);
}

static int
parse_uint(const char *s, unsigned lo, unsigned hi, unsigned *out)
{
	char *end;
	unsigned long v;

	if (*s == '\0')
		return (-1);
	errno = 0;
	v = strtoul(s, &end, 10);
	if (errno != 0 || *end != '\0' || v < lo || v > hi)
		return (-1);
	*out = (unsigned)v;
	return (0);
}

/* The options that take no value. */
static int
parse_flag(const char *a)
{
	if (strcmp(a, "--json") == 0)
		P.json = 1;
	else if (strcmp(a, "--jsonl") == 0)
		P.jsonl = 1;
	else if (strcmp(a, "--launch-only") == 0)
		P.launch_only = 1;
	else
		return (-1);
	return (0);
}

/* The options that take a number: --sm, --device and --count. */
static int
parse_number(const char *a, const char *value)
{
	unsigned v;

	if (strcmp(a, "--sm") == 0)
		return (parse_uint(value, 50, 999, &P.sm));
	if (strcmp(a, "--timeout") == 0)
		return (parse_uint(value, 1, TIMEOUT_MAX_MS, &P.timeout_ms));
	if (strcmp(a, "--device") == 0) {
		if (parse_uint(value, 0, 63, &v) != 0)
			return (-1);
		P.device_index = (int)v;
		return (0);
	}
	if (strcmp(a, "--count") == 0)
		return (parse_uint(value, BLOCK, 1u << 26, &P.count) == 0 &&
		    P.count % BLOCK == 0 ? 0 : -1);
	return (-1);
}

/* One option at argv[*i]; *i moves past a value it takes.  0: understood. */
static int
parse_option(int argc, char **argv, int *i)
{
	const char *a = argv[*i];
	int hasarg = *i + 1 < argc;

	if (parse_flag(a) == 0)
		return (0);
	if (strcmp(a, "--cudart") == 0) {
		P.cudart = 1;
		if (hasarg && argv[*i + 1][0] != '-')
			P.cudart_path = argv[++*i];
		return (0);
	}
	if (strcmp(a, "--compiler") == 0 && hasarg) {
		P.compiler = argv[++*i];
		return (0);
	}
	if (hasarg && parse_number(a, argv[*i + 1]) == 0) {
		++*i;
		return (0);
	}
	return (-1);
}

int
parse_args(int argc, char **argv)
{
	int i;

	P.sm = DEFAULT_SM;
	P.count = DEFAULT_COUNT;
	P.timeout_ms = COMPILE_TIMEOUT_MS;
	P.compiler = getenv("CUDA_NATIVE_PTX_COMPILER");
	P.cudart_path = DEFAULT_CUDART;
	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--help") == 0) {
			usage(stdout);
			exit(0);
		}
		if (parse_option(argc, argv, &i) != 0) {
			fprintf(stderr, "cuda_launch_probe: bad argument '%s'\n",
			    argv[i]);
			usage(stderr);
			return (2);
		}
	}
	if (P.json && P.jsonl) {
		fprintf(stderr, "cuda_launch_probe: --json and --jsonl "
		    "exclude each other\n");
		return (2);
	}
	return (0);
}
