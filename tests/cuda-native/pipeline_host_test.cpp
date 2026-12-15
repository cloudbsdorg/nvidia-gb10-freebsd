// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// pipeline_host_test.cpp - cuda-native test of <cuda_pipeline.h> (Track
// #2433): the copy of the targets below sm_80 is plain C++, so it runs on the
// host.  The suite compiles this file as C++ with the device keywords defined
// away, and the run checks the bytes: each of the three sizes with no zero
// fill, a part and all of the bytes zero filled, and a zero fill above the
// size.  A size that is not 4, 8 or 16 traps; the run forks nothing, so that
// case is checked in the PTX (pipeline_test.cu).

#include <cstdio>
#include <cstring>

#include "cuda_pipeline.h"

static int failures;

static void
check(bool condition, const char *what)
{
	if (condition) {
		std::printf("ok   %s\n", what);
	} else {
		std::printf("FAIL %s\n", what);
		failures++;
	}
}

/* The copy of SIZE bytes with ZFILL zero filled: the first SIZE - ZFILL
 * bytes are the source's, the rest are zero, and nothing past SIZE is
 * touched. */
static void
run(size_t size, size_t zfill)
{
	unsigned char src[32], dst[32];
	const size_t kept = zfill < size ? size - zfill : 0;
	bool good = true;
	char what[96];

	for (size_t i = 0; i < sizeof(src); i++) {
		src[i] = (unsigned char)(0x41 + i);
		dst[i] = 0xee;
	}
	__pipeline_memcpy_async(dst, src, size, zfill);
	__pipeline_commit();
	__pipeline_wait_prior(0);
	for (size_t i = 0; i < size; i++)
		good = good && dst[i] == (i < kept ? src[i] : 0);
	for (size_t i = size; i < sizeof(dst); i++)
		good = good && dst[i] == 0xee;
	std::snprintf(what, sizeof(what), "a copy of %zu bytes with %zu zero filled", size, zfill);
	check(good, what);
}

int
main()
{
	const size_t sizes[] = {4, 8, 16};

	for (size_t size : sizes) {
		run(size, 0);
		run(size, 4);
		run(size, size);
		run(size, size + 4);
		run(size, 1000);
	}
	__pipeline_wait_prior(7);
	check(true, "a wait of 7 returns");
	return failures;
}
