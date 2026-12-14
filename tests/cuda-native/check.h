/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <check.h> - the check harness the fp16 and bf16 test inputs share
 * (Track #2433).  It is included inside the host half of each input, so the
 * device compile never sees it.  Every check prints one "ok" or "FAIL" line;
 * a run's exit status is its number of failures, capped so that it can never
 * read as the suite's 77 ("no LLVM") or wrap through 256.
 */
#ifndef CUDA_NATIVE_FP16_CHECK_H_
#define CUDA_NATIVE_FP16_CHECK_H_

#include <math.h>
#include <stdio.h>

/* The most failures a run reports: the suite counts them, and a status of 77
 * would mean "LLVM is missing", which this is not. */
#define CN_FAIL_LIMIT 70

static int cn_pass;
static int cn_fail;

/* float_of_bits: the float whose IEEE 754 binary32 encoding is u. */
static float float_of_bits(unsigned int u)
{
	float f;

	__builtin_memcpy(&f, &u, sizeof f);
	return f;
}

/* bits_of_float: the IEEE 754 binary32 encoding of f. */
static unsigned int bits_of_float(float f)
{
	unsigned int u;

	__builtin_memcpy(&u, &f, sizeof u);
	return u;
}

static void bits(const char *name, unsigned int got, unsigned int want)
{
	if (got == want) {
		cn_pass++;
		printf("ok   %s\n", name);
	} else {
		cn_fail++;
		printf("FAIL %s: got 0x%x, want 0x%x\n", name, got, want);
	}
}

/* pair_bits: the 32 bits of a pair, the low lane first, without a signed
 * shift (0xBC00 << 16 overflows int and is undefined). */
static unsigned int pair_bits(unsigned short lo, unsigned short hi)
{
	return (unsigned int)lo | ((unsigned int)hi << 16);
}

/* truth: one boolean expectation, named.  The label states the claim; a
 * failure says that the asserted condition is false, never that a value is
 * "false" beside a label that also says so. */
static void truth(const char *name, int got)
{
	if (got) {
		cn_pass++;
		printf("ok   %s\n", name);
	} else {
		cn_fail++;
		printf("FAIL %s: the asserted condition is false\n", name);
	}
}

/* pow2_bits: the binary32 encoding of 2^k, k from -149 to 127. */
static unsigned int pow2_bits(int k)
{
	if (k >= -126)
		return (unsigned int)(k + 127) << 23;
	return 1u << (k + 149);		/* the binary32 subnormals */
}

#endif /* CUDA_NATIVE_FP16_CHECK_H_ */
