/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * scalar_words_test.c - the words the scalar exercises (device_math_scalar.c) compare, on the host with a stand-in kernel and no card.
 *
 * The device memory of an exercise is eight arrays of THREADS words (a, b and c in; d, e and f out; g and h spare) and the scratch words after
 * them.  A kernel that is right writes d, e, f and its scratch words, and leaves g and h as uploaded.  The test plays such a kernel for
 * every case: it takes the words that were uploaded and puts the expected words into the ones the kernel writes.  Then:
 *   - the stand-in that leaves g and h untouched must pass the compare (a run of a right kernel must not differ);
 *   - a stand-in that damages one word of g, or of h, or of d, or of the scratch words must fail it (the compare must be able to).
 * A compare that expects g and h to be zero while they are uploaded random fails the first check for every case, as a card run
 * showed: "128 of 336 words differ" for every scalar exercise, whatever the operation.
 */
#include <stdio.h>
#include <string.h>

#include "device_math_scalar.c"

#include "coherence_stand_in.h"

/* The exercise's own use of the driver is not what is tested here: the driver helpers of device_math.c are not linked, and these stand in. */
int
device_load(const char *text, CUcontext *ctx, CUmodule *module, CUfunction *fn)
{
	(void)text; (void)ctx; (void)module; (void)fn;
	return (1);
}

int
device_launch(CUfunction fn, unsigned threads, void **params)
{
	(void)fn; (void)threads; (void)params;
	return (1);
}

int
device_unload(CUmodule module, CUcontext ctx)
{
	(void)module; (void)ctx;
	return (1);
}

/* What a right kernel writes, stated here and not taken from the exercise: the arrays d, e and f, and the scratch words after the eight arrays. */
enum { KERNEL_OUTPUT_END = OUT_F + THREADS };

static int failures;

static void
check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	failures += !ok;
}

/* The device memory after a kernel that writes its outputs and nothing else: the uploaded words with d, e, f and the scratch of the case. */
static void
right_kernel(const uint32_t *in, const uint32_t *expect, uint32_t *got)
{
	memcpy(got, in, WORDS * sizeof(*got));
	memcpy(got + OUT_D, expect + OUT_D, (KERNEL_OUTPUT_END - OUT_D) * sizeof(*got));
	memcpy(got + SCRATCH, expect + SCRATCH, SPARE_WORDS * sizeof(*got));
}

int
main(void)
{
	static uint32_t in[WORDS], expect[WORDS], got[WORDS];
	static const unsigned damaged[] = { OUT_D + 5, OUT_F + 63, KERNEL_OUTPUT_END + 7, KERNEL_OUTPUT_END + THREADS + 3, SCRATCH };
	unsigned ran = 0, clean = 0, caught = 0, tried = 0;

	for (size_t n = 0; n < sizeof(cases) / sizeof(*cases); n++) {
		const struct scalar_case *c = &cases[n];

		if (c->must_fail)
			continue;
		ran++;
		expected_words(c, in, expect);
		right_kernel(in, expect, got);
		clean += compare_words(c->name, expect, got) == 0;
		for (size_t d = 0; d < sizeof(damaged) / sizeof(*damaged); d++) {
			right_kernel(in, expect, got);
			got[damaged[d]] ^= 1;
			tried++;
			caught += compare_words(c->name, expect, got) != 0;
		}
	}
	check(ran > 0 && clean == ran, "a kernel that writes its outputs and leaves g and h as uploaded passes the compare, in every case");
	check(tried == ran * (sizeof(damaged) / sizeof(*damaged)) && caught == tried,
	    "a kernel that damages a word of d, f, g, h or the scratch fails it: the compare can fail");
	printf("scalar_words_test: %s\n", failures ? "FAILED" : "PASS");
	return (failures != 0);
}
