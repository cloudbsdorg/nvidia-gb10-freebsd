/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_test.c - the main file of the OffloadBinary container test: the
 * container of clang's CUDA driver, as the runtime registers it.  The sources
 * of libcuda and libcudart are compiled into this program, so the scan of a
 * container and the registration of a fat binary are called directly.
 *
 * Usage: offload_test MODE
 *   parse     the parser: a valid image, several entries, every truncation,
 *             every field that overflows, the wrong magic and version, no
 *             entries, a member for another triple
 *   fuzz      mutated images, through the scan and through the registration
 *   handles   stale, foreign and double-freed handles
 *   threads   four threads register and unregister at once
 *   growth    N and 10N registrations: no allocation stays behind
 *
 * Each oracle is written down here, not taken from the code it checks.
 * Run under AddressSanitizer for fuzz, parse, handles and threads; under
 * ThreadSanitizer for threads.
 *
 * The concerns are one file each.  The order below is load-bearing: each part
 * uses what the parts before it define, and no part compiles on its own.
 */
#include "offload_support.c"
#include "offload_parse_valid.c"
#include "offload_parse_refused.c"
#include "offload_fuzz.c"
#include "offload_handles.c"
#include "offload_threads.c"
#include "offload_growth.c"

int
main(int argc, char **argv)
{
	if (argc >= 2) {
		if (strcmp(argv[1], "parse") == 0)
			return (parse_mode());
		if (strcmp(argv[1], "fuzz") == 0)
			return (fuzz_mode());
		if (strcmp(argv[1], "handles") == 0)
			return (handles_mode());
		if (strcmp(argv[1], "threads") == 0)
			return (threads_mode());
		if (strcmp(argv[1], "growth") == 0) {
#ifdef COUNT_ALLOC
			return (growth_mode());
#else
			fprintf(stderr, "offload_test: growth counts "
			    "allocations; build it with -DCOUNT_ALLOC and "
			    "--wrap of the allocator\n");
			return (2);
#endif
		}
	}
	fprintf(stderr, "usage: offload_test parse|fuzz|handles|threads|growth\n");
	return (2);
}
