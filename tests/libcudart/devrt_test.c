/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * devrt_test.c - what libcudadevrt.a answers: its version in three forms
 * that agree, the barrier word, and its entry list, with every question
 * asked past the end of the list too.  The program prints one line per
 * check, "ok" or "FAIL", and exits with the number of failures.
 */
#include <stdio.h>
#include <string.h>

#include "cuda_native_devrt.h"

/* The sizes the checks assume of the device runtime of this release. */
#define EXPECT_ENTRIES 3
#define EXPECT_BARRIER_BYTES 8
#define EXPECT_MIN_SM_FIRST 70
#define EXPECT_MIN_SM_DEPENDENT 90
#define VERSION_UNIT_MAJOR 10000
#define VERSION_UNIT_MINOR 100

static int failures;

static void
check(int condition, const char *what)
{
	if (condition) {
		printf("ok   %s\n", what);
	} else {
		printf("FAIL %s\n", what);
		failures++;
	}
}

int
main(void)
{
	int major = -1, minor = -1, patch = -1;
	char text[32];
	unsigned i;

	cudaNativeDevrtVersionParts(&major, &minor, &patch);
	check(major == CUDA_NATIVE_DEVRT_VERSION_MAJOR &&
	    minor == CUDA_NATIVE_DEVRT_VERSION_MINOR &&
	    patch == CUDA_NATIVE_DEVRT_VERSION_PATCH,
	    "the three version numbers are the ones of the header");
	check(cudaNativeDevrtVersion() == major * VERSION_UNIT_MAJOR +
	    minor * VERSION_UNIT_MINOR + patch,
	    "the single version number is made of the three");
	(void)snprintf(text, sizeof(text), "%d.%d.%d", major, minor, patch);
	check(strcmp(cudaNativeDevrtVersionString(), text) == 0,
	    "the version text is made of the three");
	/* An output that is NULL is skipped; the others are still filled. */
	major = -1;
	cudaNativeDevrtVersionParts(NULL, NULL, &major);
	check(major == CUDA_NATIVE_DEVRT_VERSION_PATCH,
	    "the version parts skip an output that is NULL and fill the rest");
	cudaNativeDevrtVersionParts(&major, &minor, &patch);
	check(cudaNativeDevrtBarrierBytes() == EXPECT_BARRIER_BYTES &&
	    cudaNativeDevrtBarrierBytes() == CUDA_NATIVE_DEVRT_BARRIER_BYTES,
	    "the barrier word is one 64-bit word");
	check(cudaNativeDevrtEntryCount() == EXPECT_ENTRIES,
	    "the device runtime lists its entries");
	for (i = 0; i < cudaNativeDevrtEntryCount(); i++) {
		const char *name = cudaNativeDevrtEntryName(i);

		check(name != NULL && strncmp(name, "__cuda_native_", 14) == 0,
		    "an entry is named in our own namespace");
		check(cudaNativeDevrtEntryMinSm(i) >= EXPECT_MIN_SM_FIRST,
		    "an entry names the architecture it needs");
		check(cudaNativeDevrtEntryProvided(i) == 0,
		    "an entry that libdevice does not define yet says so");
	}
	check(strcmp(cudaNativeDevrtEntryName(0),
	    "__cuda_native_grid_sync") == 0 &&
	    cudaNativeDevrtEntryMinSm(0) == EXPECT_MIN_SM_FIRST,
	    "the grid barrier needs sm_70");
	check(cudaNativeDevrtEntryMinSm(1) == EXPECT_MIN_SM_DEPENDENT &&
	    cudaNativeDevrtEntryMinSm(2) == EXPECT_MIN_SM_DEPENDENT,
	    "the dependent launch wrappers need sm_90");
	/* The error paths: a question past the end of the list. */
	check(cudaNativeDevrtEntryName(cudaNativeDevrtEntryCount()) == NULL,
	    "an entry past the end has no name");
	check(cudaNativeDevrtEntryMinSm(cudaNativeDevrtEntryCount()) == 0,
	    "an entry past the end needs no architecture");
	check(cudaNativeDevrtEntryProvided(cudaNativeDevrtEntryCount()) == 0,
	    "an entry past the end is not provided");
	check(cudaNativeDevrtEntryName(~0u) == NULL,
	    "the largest index has no name");
	return (failures);
}
