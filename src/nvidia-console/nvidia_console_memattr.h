/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _NVIDIA_CONSOLE_MEMATTR_H_
#define _NVIDIA_CONSOLE_MEMATTR_H_

#include <sys/param.h>
#include <sys/linker_set.h>

/*
 * The memory attribute a platform gives the console scanout mapping, named
 * for the status JSON.  Platforms register a provider in their own file
 * under platform/<vendor>/<product>/; the framework asks each in turn and
 * takes the first word.  A provider returns NULL when the platform is not
 * its own.
 */
struct nvc_memattr_provider {
	const char *(*memattr)(void);
};

SET_DECLARE(nvc_memattr_set, struct nvc_memattr_provider);
#define NVC_MEMATTR_PROVIDER(provider)	DATA_SET(nvc_memattr_set, provider)

#define NVC_MEMATTR_UNKNOWN	"unknown"

/* The word of the first provider that knows the platform, or "unknown". */
const char *nvc_memattr_lookup(void);

#endif
