/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_review.c - the review findings of #2429: an image read past
 * its end, the primary context nobody holds, and the run of one finding
 * by name.
 */
#include <sys/mman.h>

#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include <cuda.h>
#include "cuda_internal.h"

#include "t_shared.h"
#include "robust_test_internal.h"

/* ---- review findings of #2429: image bounds, racing frees, primary ------- */

/* cuModuleLoadData takes no length: the text ends at its NUL.  An image that
 * is cut short, or one that begins like a cubin or a fat binary and stops,
 * is read no further than its NUL: each one ends on the last byte before an
 * inaccessible page, so a read of one byte more is a fault. */
void
fake_image_bounds(void)
{
	ROBUST_TEST_T_DONE_IS_USED();
	static const struct {
		const unsigned char bytes[8];
		size_t len;	/* with the NUL */
	} images[] = {
		{ { 0 }, 1 },
		{ { 'a', 0 }, 2 },
		{ { 0x7f, 0 }, 2 },
		{ { 0x7f, 'E', 0 }, 3 },
		{ { 0x7f, 'E', 'L', 0 }, 4 },
		{ { 0x50, 0 }, 2 },
		{ { 0x50, 0xed, 0 }, 3 },
		{ { 0x50, 0xed, 0x55, 0 }, 4 },
	};
	size_t page = (size_t)getpagesize(), i;
	unsigned char *map;
	CUcontext ctx;

	ctx = make_context();
	map = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0);
	CHECK(map != MAP_FAILED);
	if (map == MAP_FAILED)
		return;
	CHECK_EQ(mprotect(map + page, page, PROT_NONE), 0);
	for (i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
		unsigned char *image = map + page - images[i].len;
		CUmodule m = NULL;
		CUresult r;

		memcpy(image, images[i].bytes, images[i].len);
		r = cuModuleLoadData(&m, image);
		/* the text is not a PTX module: it is refused, never loaded */
		CHECK(r != CUDA_SUCCESS);
		CHECK(m == NULL);
	}
	munmap(map, 2 * page);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
}

/* The review findings, all or one by name (a run of one is the red-green
 * evidence of that finding). */
unsigned review_ran;

static int
review_wants(const char *only, const char *name)
{
	int yes = only == NULL || strcmp(only, name) == 0;

	if (yes)
		review_ran++;
	return (yes);
}

void
fake_review_findings(const char *only)
{
	if (review_wants(only, "image"))
		fake_image_bounds();
	if (review_wants(only, "image"))
		leak_check("image bounds cycle", fake_image_bounds, NULL);
	if (review_wants(only, "zero"))
		fake_primary_zero_references();
	if (review_wants(only, "free")) {
		fake_free_race(RACE_ROUNDS);
		leak_check("racing free cycle", fake_free_race_cycle, NULL);
	}
	if (review_wants(only, "copy")) {
		fake_copy_free_race(RACE_ROUNDS);
		leak_check("copy against free cycle", fake_copy_free_race_cycle,
		    NULL);
	}
	if (review_wants(only, "held")) {
		fake_free_waits(CUDA_FAKE_OP_READ, HELD_DTOH, HELD_FREE);
		fake_free_waits(CUDA_FAKE_OP_WRITE, HELD_HTOD, HELD_FREEHOST);
		fake_teardown_waits_for_free();
		fake_cancel_while_waiting();
		fake_cancel_inside_call();
		fake_cancel_retain_waiting();
	}
	/* the retain cancel alone: the run of one test, named in its output */
	if (review_wants(only, "retain") && only != NULL)
		fake_cancel_retain_waiting();
	if (review_wants(only, "primary")) {
		fake_primary_race(RACE_ROUNDS);
		leak_check("primary release against retain cycle",
		    fake_primary_race_cycle, NULL);
	}
}

