/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpudecide_fake.c - the fake provider: the provider the decision core is
 * tested with.  It is never part of the installed library: the tests build
 * it into the test program, so the shipped library has no provider at all
 * and names no vendor.
 *
 * The vendor id is made up (0xfa4e), the families are made up, and the
 * feature indexes are in the fake's own range, so the fake output never
 * borrows a real feature name.
 *
 * The families:
 *   fake_new       generation gen3, rank 3: a candidate for both
 *                  architectures, firmware for both, three features (one
 *                  with a value, one that cannot be determined)
 *   fake_old       generation gen1, rank 1: below the policy floor
 *   fake_none      names the device and offers no backend at all
 *   fake_arch      the firmware is built for amd64 only
 *   fake_error     the match fails
 *   fake_tie       two candidates with the same score
 *   fake_decorated a board decorator that adds a warning
 *   fake_uncovered a candidate that is built for no architecture
 *   fake_unrated   no generation rank, under a policy floor
 *   fake_unnamed   two candidates of one score, one of them with no name
 *   fake_unnamed_only  one candidate, with no name
 *
 * Three providers are registered: "fake" claims every family, "fake_alt"
 * claims one of them with the same score (the name breaks the tie) and
 * "fake_low" claims two of them with a lower score (the score loses), one
 * of them the one "fake" fails on, where "fake_low" does not fail and
 * would serve the device: an error of a provider never falls through to a
 * lower-scoring provider.
 */
#include <sys/cdefs.h>

#include <errno.h>
#include <string.h>

#include <gpudecide/gpudecide.h>

/* A made-up vendor id. */
#define FAKE_VENDOR			0xfa4e
/* The policy floor of the fake provider: a generation below it is refused
 * with below_policy. */
#define FAKE_POLICY_MIN_RANK		2
/* The subsystem of the decorator. */
#define FAKE_DECORATOR_SUBVENDOR	0x1234
#define FAKE_DECORATOR_SUBDEVICE	0x5678
#define FAKE_DECORATOR_WARNING		"board_decorated"

static const char *const archs_both[] = { "amd64", "arm64" };
static const char *const archs_amd64[] = { "amd64" };

static const struct dev_version branch_123 = {
	"1.2.3", 1, 2, 3, 1, NULL
};
static const struct dev_version branch_090 = {
	"0.9.0", 0, 9, 0, 1, NULL
};
static const struct dev_version branch_200 = {
	"2.0.0", 2, 0, 0, 1, NULL
};
static const struct dev_version branch_100 = {
	"1.0.0", 1, 0, 0, 1, NULL
};

static const struct dev_candidate cand_new = {
	"fake-a", archs_both, 2, 20, branch_123
};
static const struct dev_candidate cand_old = {
	"fake-old-a", archs_both, 2, 10, branch_090
};
static const struct dev_candidate cand_arch = {
	"fake-amd", archs_both, 2, 15, branch_200
};
static const struct dev_candidate cand_none_arch = {
	"fake-unbuilt", NULL, 0, 5, branch_100
};

/* Two candidates of the same score; the second has no name. */
static const struct dev_candidate cand_unnamed[] = {
	{ NULL, archs_both, 2, 12, branch_100 },
	{ "fake-named", archs_both, 2, 12, branch_100 }
};
static const struct dev_candidate cand_unnamed_only[] = {
	{ NULL, archs_both, 2, 12, branch_100 }
};
static const struct dev_candidate tie_candidates[] = {
	{ "fake-tie-a", archs_both, 2, 12, branch_100 },
	{ "fake-tie-b", archs_both, 2, 12, branch_100 }
};

static const struct dev_firmware fw_both = {
	"fw_x", archs_both, 2
};
static const struct dev_firmware fw_amd64 = {
	"fw_amd", archs_amd64, 1
};

static const struct dev_feature features_new[] = {
	{ 101, "fake_display", 1, NULL, NULL },
	{ 102, "fake_letter", 1, "K", NULL },
	{ 103, "fake_missing", 0, NULL, "the fake provider does not measure it" }
};
static const struct dev_feature features_one[] = {
	{ 101, "fake_display", 1, NULL, NULL }
};

static const char *const decorator_warnings[] = {
	FAKE_DECORATOR_WARNING
};

struct fake_family {
	const char *id;			/* the key of the family */
	const char *name;		/* the name of the devices of it */
	uint16_t device;		/* the device id it covers */
	const char *generation;
	int rank;
	const struct dev_candidate *candidates;
	size_t ncandidates;
	const struct dev_firmware *firmware;
	size_t nfirmware;
	const struct dev_feature *features;
	size_t nfeatures;
	int error;			/* the match fails (for a provider that errs) */
	int decorate;			/* the board decorator applies */
};

static const struct fake_family families[] = {
	{ "fake_new", "Fake New", 0x1001, "gen3", 3,
	  &cand_new, 1, &fw_both, 1, features_new, 3, 0, 0 },
	{ "fake_old", "Fake Old", 0x1002, "gen1", 1,
	  &cand_old, 1, NULL, 0, features_one, 1, 0, 0 },
	{ "fake_none", "Fake None", 0x1003, "gen3", 3,
	  NULL, 0, NULL, 0, features_one, 1, 0, 0 },
	{ "fake_arch", "Fake Arch", 0x1004, "gen3", 3,
	  &cand_arch, 1, &fw_amd64, 1, features_one, 1, 0, 0 },
	{ "fake_error", "Fake Error", 0x1005, "gen3", 3,
	  &cand_old, 1, NULL, 0, features_one, 1, 1, 0 },
	{ "fake_tie", "Fake Tie", 0x1006, "gen3", 3,
	  tie_candidates, 2, NULL, 0, features_one, 1, 0, 0 },
	{ "fake_decorated", "Fake Decorated", 0x1007, "gen3", 3,
	  &cand_new, 1, &fw_both, 1, features_new, 3, 0, 1 },
	{ "fake_uncovered", "Fake Uncovered", 0x1008, "gen3", 3,
	  &cand_none_arch, 1, NULL, 0, features_one, 1, 0, 0 },
	{ "fake_unrated", "Fake Unrated", 0x1009, "unrated", GPUDECIDE_RANK_NONE,
	  &cand_new, 1, &fw_both, 1, features_one, 1, 0, 0 },
	{ "fake_unnamed", "Fake Unnamed", 0x100a, "gen3", 3,
	  cand_unnamed, 2, NULL, 0, features_one, 1, 0, 0 },
	{ "fake_unnamed_only", "Fake Unnamed Only", 0x100b, "gen3", 3,
	  cand_unnamed_only, 1, NULL, 0, features_one, 1, 0, 0 }
};

/* The devices every provider of the fake claims. */
static const uint16_t devices_fake[] = {
	0x1001, 0x1002, 0x1003, 0x1004, 0x1005, 0x1006, 0x1007, 0x1008,
	0x1009, 0x100a, 0x100b
};
static const uint16_t devices_fake_alt[] = {
	0x1001
};
static const uint16_t devices_fake_low[] = {
	0x1001, 0x1005
};

static const struct fake_family *
fake_family_by_device(uint16_t device)
{
	size_t i;

	for (i = 0; i < sizeof(families) / sizeof(families[0]); i++) {
		if (families[i].device == device)
			return (&families[i]);
	}
	return (NULL);
}

static const struct fake_family *
fake_family_by_id(const char *id)
{
	size_t i;

	if (id == NULL)
		return (NULL);
	for (i = 0; i < sizeof(families) / sizeof(families[0]); i++) {
		if (strcmp(families[i].id, id) == 0)
			return (&families[i]);
	}
	return (NULL);
}

static int
fake_match_devices(const struct dev_id *id, struct dev_match *m,
    const uint16_t *claimed, size_t nclaimed, int errs)
{
	const struct fake_family *f;
	size_t i;

	if (id->vendor != FAKE_VENDOR)
		return (DEV_NOT_MINE);
	for (i = 0; i < nclaimed; i++) {
		if (claimed[i] == id->device)
			break;
	}
	if (i == nclaimed)
		return (DEV_NOT_MINE);
	f = fake_family_by_device(id->device);
	if (f == NULL)
		return (DEV_NOT_MINE);
	if (f->error && errs)
		return (EIO);

	m->family = f->id;
	m->generation = f->generation;
	m->generation_rank = f->rank;
	m->policy_min_rank = FAKE_POLICY_MIN_RANK;
	m->candidates = f->candidates;
	m->ncandidates = f->ncandidates;
	m->firmware = f->firmware;
	m->nfirmware = f->nfirmware;
	m->features = f->features;
	m->nfeatures = f->nfeatures;

	/* The board decorator: keyed by the subsystem, it only adds a
	 * warning.  It never decides whether the device is supported. */
	if (f->decorate && id->subvendor == FAKE_DECORATOR_SUBVENDOR &&
	    id->subdevice == FAKE_DECORATOR_SUBDEVICE) {
		m->warnings = decorator_warnings;
		m->nwarnings = 1;
	}
	return (DEV_MINE);
}

static int
fake_match(const struct dev_id *id, struct dev_match *m)
{
	return (fake_match_devices(id, m, devices_fake,
	    sizeof(devices_fake) / sizeof(devices_fake[0]), 1));
}

static int
fake_alt_match(const struct dev_id *id, struct dev_match *m)
{
	return (fake_match_devices(id, m, devices_fake_alt,
	    sizeof(devices_fake_alt) / sizeof(devices_fake_alt[0]), 1));
}

static int
fake_low_match(const struct dev_id *id, struct dev_match *m)
{
	return (fake_match_devices(id, m, devices_fake_low,
	    sizeof(devices_fake_low) / sizeof(devices_fake_low[0]), 0));
}

static int
fake_describe(const struct dev_match *m, struct dev_desc *desc)
{
	const struct fake_family *f;

	if (m == NULL || desc == NULL)
		return (-1);
	f = fake_family_by_id(m->family);
	if (f == NULL)
		return (-1);
	desc->name = f->name;
	desc->vendor = "fake";
	return (0);
}

static const struct dev_version record_version = {
	"1.0", 1, 0, 0, 1, NULL
};

static const struct dev_provider_ops gpudecide_provider_fake = {
	"fake", 10, record_version, fake_match, fake_describe
};
static const struct dev_provider_ops gpudecide_provider_fake_alt = {
	"fake_alt", 10, record_version, fake_alt_match, fake_describe
};
static const struct dev_provider_ops gpudecide_provider_fake_low = {
	"fake_low", 5, record_version, fake_low_match, fake_describe
};

GPUDECIDE_PROVIDER(fake);
GPUDECIDE_PROVIDER(fake_alt);
GPUDECIDE_PROVIDER(fake_low);
