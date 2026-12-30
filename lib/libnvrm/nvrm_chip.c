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
#include <sys/param.h>

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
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

/* The architecture a chip is: the one its chipset names group, else the one
 * of its first compute row; 0 when it names none. */
static uint64_t
chip_architecture(const nvrm_chip *chip)
{
	if (chip->chipset.count != 0)
		return (chip->chipset.architecture);
	if (chip->ncompute != 0)
		return (chip->compute[0].architecture);
	return (0);
}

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
		    nfamily_rows < NVRM_CHIP_FAMILIES_MAX; f++) {
			family_rows[nfamily_rows] = chips[i]->families[f];
			family_rows[nfamily_rows].chip = chips[i];
			family_rows[nfamily_rows].architecture =
			    chip_architecture(chips[i]);
			nfamily_rows++;
		}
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

/* Do the rows of the chip leave a choice?  A second default row, or an
 * implementation two rows name. */
static int
rows_ambiguous(const nvrm_chip *chip)
{
	unsigned a, b, i, k;
	int defaults = 0;

	for (a = 0; a < chip->nfamilies; a++) {
		if (chip->families[a].impls == NULL) {
			if (++defaults > 1)
				return (1);
			continue;
		}
		for (b = a + 1; b < chip->nfamilies; b++) {
			if (chip->families[b].impls == NULL)
				continue;
			for (i = 0; chip->families[a].impls[i] != UINT64_MAX; i++)
				for (k = 0; chip->families[b].impls[k] !=
				    UINT64_MAX; k++)
					if (chip->families[a].impls[i] ==
					    chip->families[b].impls[k])
						return (1);
		}
	}
	return (0);
}

/*
 * A chip is refused (-1) when it is NULL, when a row array is missing for its
 * count, when it names a chipset architecture another chip already names (the
 * lookups take one group of chipset names per architecture), or when it would
 * not fit: the chips, or the family rows of all of them, are bounded.
 * Time: O(chips).  Space: O(1).
 */
/* Does the registry, as it is, refuse the chip?  Called with the lock held.
 * Full; a chip of an architecture one already is (the lookups take one chip
 * for an architecture, and the registry order never decides); rows that leave
 * a choice. */
static int
registration_refused(const nvrm_chip *chip)
{
	uint64_t arch = chip_architecture(chip);
	unsigned i;

	/* nfamily_rows is at most the bound, so the subtraction cannot wrap */
	if (nchips >= NVRM_CHIP_MAX ||
	    chip->nfamilies > NVRM_CHIP_FAMILIES_MAX - nfamily_rows)
		return (1);
	for (i = 0; arch != 0 && i < nchips; i++)
		if (arch == chip_architecture(chips[i]))
			return (1);
	return (rows_ambiguous(chip));
}

int
nvrm_chip_register(const nvrm_chip *chip)
{
	int rc = 0;

	if (chip == NULL || (chip->nfamilies != 0 && chip->families == NULL) ||
	    (chip->ncompute != 0 && chip->compute == NULL) ||
	    (chip->chipset.count != 0 && chip->chipset.chips == NULL))
		return (-1);
	(void)pthread_mutex_lock(&chip_lock);
	chips_build();
	if (registration_refused(chip))
		rc = -1;
	else {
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

const nvrm_compute_row *
nvrm_compute_row_for(uint64_t architecture, uint64_t implementation)
{
	const nvrm_chip *const *list;
	unsigned c, i, n;

	list = nvrm_chip_list(&n);
	/* Time: O(the compute rows of all chips).  Space: O(1). */
	for (c = 0; c < n; c++) {
		for (i = 0; i < list[c]->ncompute; i++) {
			const nvrm_compute_row *r = &list[c]->compute[i];

			if (r->architecture == architecture &&
			    (r->implementation == UINT64_MAX ||
			    r->implementation == implementation))
				return (r);
		}
	}
	return (NULL);
}

int
nvrm_chip_architecture_known(uint64_t architecture)
{
	const nvrm_chip *const *list;
	unsigned c, n;

	list = nvrm_chip_list(&n);
	for (c = 0; architecture != 0 && c < n; c++)
		if (chip_architecture(list[c]) == architecture)
			return (1);
	return (0);
}

const nvrm_compute_row *
nvrm_compute_row_for_sm(uint64_t architecture, uint64_t rm_sm)
{
	const nvrm_chip *const *list;
	unsigned c, i, n;

	list = nvrm_chip_list(&n);
	/* only the rows of the architecture: the number is a key, and the
	 * same number in another architecture is another chip */
	for (c = 0; c < n; c++) {
		for (i = 0; i < list[c]->ncompute; i++) {
			const nvrm_compute_row *r = &list[c]->compute[i];

			if (r->architecture == architecture && r->rm_sm == rm_sm)
				return (r);
		}
	}
	return (NULL);
}

int
nvrm_compute_capability_for(uint64_t architecture, uint64_t implementation,
    uint32_t *major, uint32_t *minor)
{
	const nvrm_compute_row *r = nvrm_compute_row_for(architecture,
	    implementation);

	if (r == NULL)
		return (0);
	*major = r->major;
	*minor = r->minor;
	return (1);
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

const nvrm_family *
nvrm_chip_find(uint64_t architecture, uint64_t implementation)
{
	unsigned n;
	const nvrm_family *rows = nvrm_family_rows(&n);

	if (architecture == 0)
		return (NULL);	/* zero is no architecture, not a matchable one */
	return (nvrm_family_match(rows, n, architecture, implementation));
}

/* The classes a row requires of a device, in the order they are checked, each
 * with its name for the message: those the channel cannot be made without.
 * The usermode class is the slot after the last of the channel's.  The other
 * slots are bound when the device lists them. */
#define SLOT_USERMODE	NVRM_RM_CLS__COUNT
static const struct {
	unsigned	slot;
	const char	*label;
} required_slots[] = {
	{ NVRM_RM_CLS_GPFIFO, "GPFIFO" },
	{ NVRM_RM_CLS_COMPUTE, "compute" },
	{ NVRM_RM_CLS_COPY, "copy" },
	{ SLOT_USERMODE, "usermode" },
};

static uint32_t
row_slot(const nvrm_family *row, unsigned slot)
{
	switch (slot) {
	case NVRM_RM_CLS_3D:
		return (row->cls_eng3d);
	case NVRM_RM_CLS_COMPUTE:
		return (row->cls_compute);
	case NVRM_RM_CLS_I2M:
		return (row->cls_i2m);
	case NVRM_RM_CLS_2D:
		return (row->cls_eng2d);
	case NVRM_RM_CLS_COPY:
		return (row->cls_copy);
	case NVRM_RM_CLS_GPFIFO:
		return (row->cls_gpfifo);
	case SLOT_USERMODE:
		return (row->cls_usermode);
	default:
		return (0);
	}
}

static int
class_in(const uint32_t *classes, unsigned nclasses, uint32_t cls)
{
	unsigned j;

	for (j = 0; j < nclasses; j++)
		if (classes[j] == cls)
			return (1);
	return (0);
}

uint32_t
nvrm_family_slot_class(const nvrm_family *row, unsigned slot,
    const uint32_t *classes, unsigned nclasses)
{
	uint32_t cls = row_slot(row, slot);

	return (cls != 0 && class_in(classes, nclasses, cls) ? cls : 0);
}

int
nvrm_chip_resolve(uint64_t architecture, uint64_t implementation,
    const uint32_t *classes, unsigned nclasses, nvrm_family *row,
    char *err, size_t errlen)
{
	const nvrm_family *f = nvrm_chip_find(architecture, implementation);
	unsigned i;
	uint32_t cls;

	if (f == NULL) {
		snprintf(err, errlen, "architecture 0x%jx (implementation "
		    "0x%jx) is one no chip of this library names",
		    (uintmax_t)architecture, (uintmax_t)implementation);
		return (NVRM_E_NOTSUP);
	}
	/* a class the row requires and does not have is as much a refusal as
	 * one the device does not list: nothing is bound with class 0 */
	for (i = 0; i < nitems(required_slots); i++) {
		cls = row_slot(f, required_slots[i].slot);
		if (cls == 0)
			goto none;
		if (!class_in(classes, nclasses, cls))
			goto missing;
	}
	*row = *f;
	return (NVRM_OK);
none:
	snprintf(err, errlen, "the %s row of chip %s names no %s class, which "
	    "a channel cannot be made without (architecture 0x%jx)", f->name,
	    f->chip->dir, required_slots[i].label, (uintmax_t)architecture);
	return (NVRM_E_NOTSUP);
missing:
	snprintf(err, errlen, "the device does not list class 0x%04x, the %s "
	    "class which the %s row of chip %s requires (architecture 0x%jx, "
	    "implementation 0x%jx)", cls, required_slots[i].label, f->name,
	    f->chip->dir, (uintmax_t)architecture, (uintmax_t)implementation);
	return (NVRM_E_NOTSUP);
}

/* No board needs a decorator yet; the terminator keeps the table non-empty. */
const nvrm_decorator nvrm_decorator_table[] = {
	{ .name = NULL, .caps = { { .index = -1 } } },
};
