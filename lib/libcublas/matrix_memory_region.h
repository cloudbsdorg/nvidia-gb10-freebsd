/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CB_MATRIX_MEMORY_REGION_H_
#define CB_MATRIX_MEMORY_REGION_H_

#include "gemm_math.h"

/* Only the bytes touched by each column or vector entry belong to a region.
 * All segments have positive width and the step is at least that width. */
struct cb_memory_region {
	uintptr_t first;
	uint64_t width, step, count;
};

static inline CB_HD uint64_t
cb_memory_final_offset(const struct cb_memory_region *region)
{
	return ((region->count - 1) * region->step + region->width - 1);
}

static inline CB_HD bool
cb_memory_region_fits(const struct cb_memory_region *region)
{
	if (region->first == 0 || region->count == 0 || region->width == 0 ||
	    region->step < region->width || region->width > PTRDIFF_MAX)
		return (false);
	const uint64_t before_last = region->count - 1;

	if (before_last != 0 && region->step >
	    (PTRDIFF_MAX - region->width) / before_last)
		return (false);
	return (cb_memory_final_offset(region) <= UINTPTR_MAX - region->first);
}

/* The validated regions are ordered along their strides. Skip directly
 * to the first segment that could meet the other's current segment. */
static inline CB_HD bool
cb_memory_regions_overlap(const struct cb_memory_region *a,
    const struct cb_memory_region *b)
{
	if (a->first > b->first + cb_memory_final_offset(b) ||
	    b->first > a->first + cb_memory_final_offset(a))
		return (false);
	for (uint64_t i = 0, j = 0; i < a->count && j < b->count;) {
		const uintptr_t a_start = a->first + i * a->step;
		const uintptr_t b_start = b->first + j * b->step;

		if (a_start <= b_start) {
			const uintptr_t distance = b_start - a_start;

			if (distance < a->width)
				return (true);
			i += 1 + (distance - a->width) / a->step;
		} else {
			const uintptr_t distance = a_start - b_start;

			if (distance < b->width)
				return (true);
			j += 1 + (distance - b->width) / b->step;
		}
	}
	return (false);
}

#endif /* CB_MATRIX_MEMORY_REGION_H_ */
