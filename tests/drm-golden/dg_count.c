/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_count.c - counted lists for drm-golden(8) (Track #2381): arrays sized
 * from the counts a DRM list ioctl reports, with a clear refusal for a count
 * no real device has, and the growing id set and blob set of a recording.
 */

#include "dg.h"

#include <stdio.h>
#include <stdlib.h>

int dg_refused;

void
dg_refuse(const char *what, uint32_t count, uint32_t limit)
{
	fprintf(stderr, "drm-golden: refusing %s: the driver names %u, more "
	    "than the %u a recording takes; this is not a card this tool can "
	    "describe\n", what, count, limit);
	dg_refused = 1;
}

void
dg_changed(const char *what, uint32_t first, uint32_t second)
{
	fprintf(stderr, "drm-golden: %s changed while it was read (%u, then "
	    "%u); record again with the display idle\n", what, first, second);
	dg_refused = 1;
}

void
dg_out_of_memory(const char *what)
{
	fprintf(stderr, "drm-golden: out of memory for %s\n", what);
	dg_refused = 1;
}

void *
dg_counted(uint32_t count, size_t elem, const char *what)
{
	void *p;

	if (count > DG_COUNT_LIMIT) {
		dg_refuse(what, count, DG_COUNT_LIMIT);
		return (NULL);
	}
	p = calloc(count > 0 ? count : 1, elem);
	if (p == NULL)
		dg_out_of_memory(what);
	return (p);
}

int
dg_idset_add(struct dg_idset *set, uint32_t id)
{
	uint32_t i, cap;
	uint32_t *grown;

	for (i = 0; i < set->n; i++)
		if (set->v[i] == id)
			return (0);
	if (set->n == set->cap) {
		cap = set->cap == 0 ? 16 : set->cap * 2;
		if (cap > DG_COUNT_LIMIT) {
			dg_refuse("properties", cap, DG_COUNT_LIMIT);
			return (-1);
		}
		grown = realloc(set->v, cap * sizeof(*grown));
		if (grown == NULL) {
			dg_out_of_memory("properties");
			return (-1);
		}
		set->v = grown;
		set->cap = cap;
	}
	set->v[set->n++] = id;
	return (0);
}

void
dg_idset_free(struct dg_idset *set)
{
	free(set->v);
	set->v = NULL;
	set->n = set->cap = 0;
}

void
dg_blobset_free(struct dg_blobset *bs)
{
	int i;

	for (i = 0; i < bs->n; i++)
		free(bs->data[i]);
	free(bs->data);
	free(bs->id);
	free(bs->len);
	bs->data = NULL;
	bs->id = bs->len = NULL;
	bs->n = bs->cap = 0;
}
