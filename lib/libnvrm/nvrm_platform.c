/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_platform.c - the platform registry (nvrm_platform.h): the platforms
 * built in, and the lookups over them.  It holds no platform data: every
 * name and rule comes from platform/<arch>/.
 */
#include <string.h>

#include "nvrm_platform.h"

/* The built-in platforms: one line per platform/<arch>/ in
 * platform/nvrm_platforms.def. */
#define NVRM_PLATFORM(name)	extern const nvrm_platform nvrm_platform_##name;
#include "platform/nvrm_platforms.def"
#undef NVRM_PLATFORM

static const struct {
	const char		*name;	/* the name in the registry file */
	const nvrm_platform	*platform;
} platforms[] = {
#define NVRM_PLATFORM(name)	{ #name, &nvrm_platform_##name },
#include "platform/nvrm_platforms.def"
#undef NVRM_PLATFORM
};

#define NPLATFORMS	(sizeof(platforms) / sizeof(platforms[0]))

const nvrm_platform *
nvrm_platform_host(void)
{
	unsigned i;

	for (i = 0; i < NPLATFORMS; i++)
		if (platforms[i].platform->native)
			return (platforms[i].platform);
	for (i = 0; i < NPLATFORMS; i++)
		if (platforms[i].platform->fallback)
			return (platforms[i].platform);
	return (platforms[0].platform);
}

const nvrm_platform *
nvrm_platform_by_name(const char *name)
{
	unsigned i;

	for (i = 0; i < NPLATFORMS; i++)
		if (strcmp(platforms[i].name, name) == 0)
			return (platforms[i].platform);
	return (NULL);
}
