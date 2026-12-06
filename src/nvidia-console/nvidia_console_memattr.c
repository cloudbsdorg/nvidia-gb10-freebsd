/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The memory attribute of the scanout mapping: the framework side.  It names
 * no platform; each platform's provider lives under platform/.
 */

#include <sys/param.h>
#include <sys/systm.h>

#include "nvidia_console_memattr.h"

static const char *
nvc_memattr_none(void)
{

	return (NULL);
}

/* An entry that keeps the set non-empty on a platform with no provider. */
static struct nvc_memattr_provider nvc_memattr_provider_none = {
	.memattr = nvc_memattr_none
};
NVC_MEMATTR_PROVIDER(nvc_memattr_provider_none);

const char *
nvc_memattr_lookup(void)
{
	struct nvc_memattr_provider **provider;
	const char *word;

	/* Time: O(registered providers). Space: O(1). */
	SET_FOREACH(provider, nvc_memattr_set) {
		word = (*provider)->memattr();
		if (word != NULL)
			return (word);
	}
	return (NVC_MEMATTR_UNKNOWN);
}
