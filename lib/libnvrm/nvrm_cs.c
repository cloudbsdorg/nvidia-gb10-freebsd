/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_cs.c - the compute classes the launch path knows: the rows the chips
 * name (nvrm_chip.cs), looked up by class.  The core (nvrm_compute.c) names
 * no chip: everything that depends on the class is behind a row, and the rows
 * are data of chips/<family>/ and chips/shared/.  A row two chips share is
 * one row.
 */
#include <stdio.h>

#include "nvrm_chip.h"
#include "nvrm_cs.h"

const nvrm_cs_class *
nvrm_cs_class_find(uint32_t cls)
{
	const nvrm_chip *const *list;
	unsigned c, j, n;

	list = nvrm_chip_list(&n);
	/* the row whose list holds cls: the classes in it, not the ones
	 * between them
	 * Time: O(chips * classes).  Space: O(1). */
	for (c = 0; c < n; c++) {
		if (list[c]->cs == NULL)
			continue;
		for (j = 0; j < list[c]->cs->nclasses; j++)
			if (list[c]->cs->classes[j] == cls)
				return (list[c]->cs);
	}
	return (NULL);
}

uint32_t
nvrm_cs_class_lowest(void)
{
	const nvrm_chip *const *list;
	unsigned c, j, n;
	uint32_t low = UINT32_MAX;

	list = nvrm_chip_list(&n);
	for (c = 0; c < n; c++) {
		if (list[c]->cs == NULL)
			continue;
		for (j = 0; j < list[c]->cs->nclasses; j++)
			if (list[c]->cs->classes[j] < low)
				low = list[c]->cs->classes[j];
	}
	return (low);
}

uint32_t
nvrm_cs_class_highest(void)
{
	const nvrm_chip *const *list;
	unsigned c, j, n;
	uint32_t high = 0;

	list = nvrm_chip_list(&n);
	for (c = 0; c < n; c++) {
		if (list[c]->cs == NULL)
			continue;
		for (j = 0; j < list[c]->cs->nclasses; j++)
			if (list[c]->cs->classes[j] > high)
				high = list[c]->cs->classes[j];
	}
	return (high);
}

/* Is the row already listed by an older chip? */
static int
row_listed(const nvrm_chip *const *list, unsigned nchips, unsigned idx)
{
	unsigned i;

	for (i = idx + 1; i < nchips; i++)
		if (list[i]->cs == list[idx]->cs)
			return (1);
	return (0);
}

void
nvrm_cs_class_list(char *buf, size_t len)
{
	const nvrm_chip *const *list;
	size_t n = 0;
	unsigned c, j, nchips;
	int r;	/* a negative count is a huge size_t below: cut like the rest */

	if (len == 0)
		return;
	buf[0] = '\0';
	list = nvrm_chip_list(&nchips);
	/* the oldest chip first, each row once
	 * Time: O(chips^2 + chips * classes).  Space: O(1). */
	for (c = nchips; c > 0; c--) {
		const nvrm_cs_class *row = list[c - 1]->cs;

		if (row == NULL || row_listed(list, nchips, c - 1))
			continue;
		for (j = 0; j < row->nclasses; j++) {
			r = snprintf(buf + n, len - n, "%s0x%04x",
			    n == 0 ? "" : ", ", row->classes[j]);
			/* cut to fit: what fitted is in buf, terminated */
			if ((size_t)r >= len - n)
				return;
			n += (size_t)r;
		}
	}
}
