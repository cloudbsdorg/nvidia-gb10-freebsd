/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test.c - the misuse, concurrency and leak tests of libcuda
 * (testing-standard rules 17 to 20): bad and stale handles, double frees,
 * use after the context is destroyed, concurrent launches from several
 * threads, and the resources left behind after N and after 10N repetitions.
 *
 * The library sources are compiled into this program (CUDA_NATIVE_TESTING),
 * so the fake launch executor and the nvrm launch ops are reachable.  Two
 * halves:
 *   fake  the public API on the fake backend (CUDA_NATIVE_BACKEND=fake)
 *   nvrm  the launch ops of the nvrm provider against a scripted compute
 *         interface of libnvrm whose calls are safe to make from threads
 *
 * The program is one program in several translation units: this file keeps
 * the modes of the program and the order of the checks, and the concerns
 * live in the units of robust_test_<concern>.c.
 *
 * Usage: robust_test fake | nvrm | all | review-image | review-zero |
 *        review-free | review-copy | review-held | review-primary |
 *        review-retain
 * The checks are made on the main thread: a worker records what it saw in
 * its own slot and the main thread checks the slots after the join, so the
 * counters of the checks are not shared with the workers.
 */
#include <stdio.h>
#include <string.h>

#include <cuda.h>
#include "t_shared.h"
#include "robust_test_internal.h"

/* The fake half: the checks in the order they run. */
static int
test_fake(void)
{
	leak_counters_work();
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	fake_bad_handles();
	fake_double_free();
	fake_use_after_destroy();
	fake_cross_context();
	fake_threads();
	fake_threads_contexts();
	fake_review_findings(NULL);
	leak_check("fake cycle", fake_cycle, NULL);
	leak_check("fake abandoned cycle", fake_cycle_abandoned, NULL);
	return (0);
}

int
main(int argc, char **argv)
{
	const char *which = argc > 1 ? argv[1] : "all";
	int all = strcmp(which, "all") == 0;

	if (strncmp(which, "review-", 7) == 0) {
		static const char *const names[] = { "image", "zero", "free",
		    "copy", "held", "primary", "retain" };
		unsigned i;

		for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
			if (strcmp(which + 7, names[i]) == 0)
				break;
		if (i == sizeof(names) / sizeof(names[0])) {
			fprintf(stderr, "usage: robust_test fake | nvrm | all | "
			    "review-image | review-zero | review-free | "
			    "review-copy | review-held | review-primary | "
			    "review-retain\n");
			return (2);
		}
		CHECK_EQ(cuInit(0), CUDA_SUCCESS);
		fake_review_findings(which + 7);
		if (review_ran == 0) {
			fprintf(stderr, "robust_test: %s ran nothing\n", which);
			return (2);
		}
		return (t_done("robust_test"));
	}
	if (!all && strcmp(which, "fake") != 0 && strcmp(which, "nvrm") != 0) {
		fprintf(stderr, "usage: robust_test fake|nvrm|all|review-NAME (see the header)\n");
		return (2);
	}
	if (all || strcmp(which, "fake") == 0)
		test_fake();
	if (all || strcmp(which, "nvrm") == 0)
		test_nvrm();
	return (t_done("robust_test"));
}
