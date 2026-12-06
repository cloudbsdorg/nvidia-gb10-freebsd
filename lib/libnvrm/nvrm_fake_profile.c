/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_profile.c - the list of the fake profiles: the names the fake
 *   backend accepts, read from the table the build links (test builds link the
 *   made-up profiles, the installed library none).
 */

#include <stdint.h>
#include <string.h>

#include "nvrm_fake_priv.h"

/* The profile table is the one list of the names: the refusal of an unknown
 * name and the tests read it from here. */
unsigned
nvrm_fake_profile_count(void)
{
	return ((unsigned)nvrm_fake_profile_total);
}

const char *
nvrm_fake_profile_name(unsigned i)
{
	return (i < nvrm_fake_profile_total ? nvrm_fake_profiles[i].name : NULL);
}

/* "discrete, unified, ..." for the message about an unknown name; a list
 * longer than len is cut (strlcat), never overrun. */
void
nvrm_fake_profile_names(char *buf, size_t len)
{
	unsigned i;

	buf[0] = '\0';
	for (i = 0; i < nvrm_fake_profile_total; i++) {
		if (i != 0)
			(void)strlcat(buf, ", ", len);
		(void)strlcat(buf, nvrm_fake_profiles[i].name, len);
	}
}
