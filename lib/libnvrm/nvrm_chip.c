/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_chip.c - the chip registry (nvrm_chip.h): the built-in chips, the
 * made-up ones a test registers, and the lookups over all of them.  It holds
 * no chip data: every row, name and class comes from chips/<family>/.
 *
 * Board decorators are PCI-subsystem entries that only add or override
 * options and never decide support.  No decorator goes in without a real
 * board that needs it, so the table is empty today.
 */
#include <pthread.h>
#include <stdbool.h>
#include <string.h>

#include "nvrm_internal.h"

/* The built-in chips: one line per chips/<family>/ in chips/nvrm_chips.def. */
#define NVRM_CHIP(name)	extern const nvrm_chip nvrm_chip_##name;
#include "chips/nvrm_chips.def"
#undef NVRM_CHIP

static const nvrm_chip *const builtin_chips[] = {
#define NVRM_CHIP(name)	&nvrm_chip_##name,
#include "chips/nvrm_chips.def"
#undef NVRM_CHIP
};

#define NBUILTIN	(sizeof(builtin_chips) / sizeof(builtin_chips[0]))

static pthread_mutex_t chip_lock = PTHREAD_MUTEX_INITIALIZER;
static const nvrm_chip *extras[NVRM_CHIP_MAX];	/* made-up chips, oldest first */
static unsigned nextras;
static const nvrm_chip *chips[NVRM_CHIP_MAX];	/* all, newest first */
static unsigned nchips;
static nvrm_family family_rows[NVRM_CHIP_FAMILIES_MAX];
static unsigned nfamily_rows;
static bool dirty = true;

/* The list: the made-up chips (newest first), then the built-in ones.  Called
 * with the lock held. */
static void
chips_build(void)
{
	unsigned i, f;

	if (!dirty)
		return;
	nchips = 0;
	for (i = nextras; i > 0; i--)
		chips[nchips++] = extras[i - 1];
	for (i = 0; i < NBUILTIN; i++)
		chips[nchips++] = builtin_chips[i];
	/* the registration refuses a chip whose rows would not fit, and the
	 * built-in rows are few (a test counts them): nothing is cut here */
	nfamily_rows = 0;
	for (i = 0; i < nchips; i++)
		for (f = 0; f < chips[i]->nfamilies &&
		    nfamily_rows < NVRM_CHIP_FAMILIES_MAX; f++)
			family_rows[nfamily_rows++] = chips[i]->families[f];
	dirty = false;
}

const nvrm_chip *const *
nvrm_chip_list(unsigned *count)
{
	(void)pthread_mutex_lock(&chip_lock);
	chips_build();
	*count = nchips;
	(void)pthread_mutex_unlock(&chip_lock);
	return (chips);
}

/*
 * A chip is refused (-1) when it is NULL, when a row array is missing for its
 * count, when it names a chipset architecture another chip already names (the
 * lookups take one group of chipset names per architecture), or when it would
 * not fit: the chips, or the family rows of all of them, are bounded.
 * Time: O(chips).  Space: O(1).
 */
int
nvrm_chip_register(const nvrm_chip *chip)
{
	unsigned i;
	int rc = 0;

	if (chip == NULL || (chip->nfamilies != 0 && chip->families == NULL) ||
	    (chip->ncompute != 0 && chip->compute == NULL) ||
	    (chip->chipset.count != 0 && chip->chipset.chips == NULL))
		return (-1);
	(void)pthread_mutex_lock(&chip_lock);
	chips_build();
	/* nfamily_rows is at most the bound, so the subtraction cannot wrap */
	if (nchips >= NVRM_CHIP_MAX ||
	    chip->nfamilies > NVRM_CHIP_FAMILIES_MAX - nfamily_rows)
		rc = -1;
	for (i = 0; rc == 0 && i < nchips; i++)
		if (chip->chipset.count != 0 && chips[i]->chipset.count != 0 &&
		    chips[i]->chipset.architecture == chip->chipset.architecture)
			rc = -1;
	if (rc == 0) {
		extras[nextras++] = chip;
		dirty = true;
	}
	(void)pthread_mutex_unlock(&chip_lock);
	return (rc);
}

void
nvrm_chip_unregister_all(void)
{
	(void)pthread_mutex_lock(&chip_lock);
	nextras = 0;
	dirty = true;
	(void)pthread_mutex_unlock(&chip_lock);
}

const nvrm_family *
nvrm_family_rows(unsigned *count)
{
	unsigned n;

	(void)nvrm_chip_list(&n);
	*count = nfamily_rows;
	return (family_rows);
}

int
nvrm_compute_capability_for(uint64_t architecture, uint64_t implementation,
    uint32_t *major, uint32_t *minor)
{
	const nvrm_chip *const *list;
	unsigned c, i, n;

	list = nvrm_chip_list(&n);
	/* Time: O(the compute rows of all chips).  Space: O(1). */
	for (c = 0; c < n; c++) {
		for (i = 0; i < list[c]->ncompute; i++) {
			const nvrm_compute_row *r = &list[c]->compute[i];

			if (r->architecture != architecture ||
			    (r->implementation != UINT64_MAX &&
			    r->implementation != implementation))
				continue;
			*major = r->major;
			*minor = r->minor;
			return (1);
		}
	}
	return (0);
}

const char *
nvrm_chipset_name_for(uint64_t architecture, uint64_t implementation)
{
	const nvrm_chip *const *list;
	unsigned c, i, n;

	list = nvrm_chip_list(&n);
	for (c = 0; c < n; c++) {
		const nvrm_chipset_arch *a = &list[c]->chipset;

		if (a->count == 0 || a->architecture != architecture)
			continue;
		for (i = 0; i < a->count; i++)
			if (a->chips[i].implementation == implementation)
				return (a->chips[i].name);
		return (NULL);
	}
	return (NULL);
}

/*
 * The (architecture, implementation) pairs the chipset names know, two
 * numbers per pair, the lowest architecture first.  The test walks them with
 * the compute capability rows: the two must agree on the chips they name.
 */
unsigned
nvrm_chipset_pairs(uint64_t *pairs, unsigned max)
{
	const nvrm_chip *const *list;
	const nvrm_chipset_arch *best;
	unsigned c, i, n, count = 0;
	uint64_t last = 0;
	bool any = false;

	list = nvrm_chip_list(&n);
	/* Time: O(chips^2 + chipsets).  Space: O(1). */
	for (;;) {
		best = NULL;
		for (c = 0; c < n; c++) {
			const nvrm_chipset_arch *a = &list[c]->chipset;

			if (a->count == 0 || (any && a->architecture <= last))
				continue;
			if (best == NULL || a->architecture < best->architecture)
				best = a;
		}
		if (best == NULL)
			return (count);
		for (i = 0; i < best->count; i++) {
			if (count + 2 > max)
				return (count);
			pairs[count++] = best->architecture;
			pairs[count++] = best->chips[i].implementation;
		}
		last = best->architecture;
		any = true;
	}
}

/*
 * The (architecture, implementation) pairs the compute capability rows know,
 * two numbers per pair, the oldest chip first.  A pair whose implementation
 * is UINT64_MAX covers every implementation of that architecture.
 */
unsigned
nvrm_compute_pairs(uint64_t *pairs, unsigned max)
{
	const nvrm_chip *const *list;
	unsigned c, i, n, count = 0;

	list = nvrm_chip_list(&n);
	for (c = n; c > 0; c--) {
		for (i = 0; i < list[c - 1]->ncompute; i++) {
			if (count + 2 > max)
				return (count);
			pairs[count++] = list[c - 1]->compute[i].architecture;
			pairs[count++] = list[c - 1]->compute[i].implementation;
		}
	}
	return (count);
}

uint32_t
nvrm_chip_chan_class(unsigned slot, const uint32_t *classes, unsigned nclasses)
{
	const nvrm_chip *const *list;
	unsigned c, j, n;

	list = nvrm_chip_list(&n);
	for (c = 0; c < n; c++) {
		uint32_t cls = list[c]->chan_class[slot];

		if (cls == 0)
			continue;
		for (j = 0; j < nclasses; j++)
			if (classes[j] == cls)
				return (cls);
	}
	return (0);
}

uint32_t
nvrm_chip_usermode_class(const uint32_t *classes, unsigned nclasses)
{
	const nvrm_chip *const *list;
	unsigned c, j, n;

	list = nvrm_chip_list(&n);
	for (c = 0; c < n; c++) {
		uint32_t cls = list[c]->usermode_class;

		if (cls == 0)
			continue;
		for (j = 0; j < nclasses; j++)
			if (classes[j] == cls)
				return (cls);
	}
	return (0);
}

/* No board needs a decorator yet; the terminator keeps the table non-empty. */
const nvrm_decorator nvrm_decorator_table[] = {
	{ .name = NULL, .caps = { { .index = -1 } } },
};
