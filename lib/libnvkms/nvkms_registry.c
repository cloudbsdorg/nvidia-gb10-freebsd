/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Read-only provider registry. Explicit references keep providers reachable
 * when an application links the static archive.
 */

#include <sys/param.h>

#include <string.h>

#include "nvkms_backend.h"

#define NVKMS_PROVIDER(source) extern const nvkms_backend_ops source##_ops;
#include "nvkms_provider_table.h"
#undef NVKMS_PROVIDER

static const nvkms_backend_ops *const providers[] = {
#define NVKMS_PROVIDER(source) &source##_ops,
#include "nvkms_provider_table.h"
#undef NVKMS_PROVIDER
};

const nvkms_backend_ops *
nvkms_backend_select(const char *name)
{
	size_t i;

	if (name == NULL)
		return (providers[0]);
	for (i = 0; i < nitems(providers); i++)
		if (strcmp(providers[i]->name, name) == 0)
			return (providers[i]);
	return (NULL);
}

/* Leave room in CLI diagnostics for registered names and recovery. */
#define NVKMS_BACKEND_NAME_PREVIEW 48

void
nvkms_backend_name_error(const char *name, bool from_env, char *err,
    size_t errlen)
{
	const char *suffix = strnlen(name, NVKMS_BACKEND_NAME_PREVIEW + 1) >
	    NVKMS_BACKEND_NAME_PREVIEW ? "..." : "";
	size_t i;

	if (err == NULL || errlen == 0)
		return;
	(void)snprintf(err, errlen, from_env ?
	    "invalid NVKMS_BACKEND \"%.*s%s\" (known: " :
	    "unknown backend \"%.*s%s\" (known: ",
	    NVKMS_BACKEND_NAME_PREVIEW, name, suffix);
	for (i = 0; i < nitems(providers); i++) {
		if (i != 0)
			(void)strlcat(err, ", ", errlen);
		(void)strlcat(err, providers[i]->name, errlen);
	}
	(void)strlcat(err, from_env ? "). Set a listed backend or unset NVKMS_BACKEND" :
	    ")", errlen);
}
