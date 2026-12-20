/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_registry.c - the backend registry: registration, the built-in
 *   providers and the selection by name.
 */

#include <pthread.h>
#include <string.h>

#include "nvkms_backend.h"

#define NVKMS_MAX_BACKENDS	8

static const nvkms_backend_ops *registry[NVKMS_MAX_BACKENDS];
static unsigned nregistered;
/* The built-in providers are registered once, by the first select, however
 * many threads race to it (pthread_once: libnvkms links libthr for this). */
static pthread_once_t builtins_once = PTHREAD_ONCE_INIT;

int
nvkms_backend_register(const nvkms_backend_ops *ops)
{
	if (nregistered == NVKMS_MAX_BACKENDS)
		return (NVKMS_E_INVAL);
	registry[nregistered++] = ops;
	return (NVKMS_OK);
}

static void
register_builtins(void)
{
	(void)nvkms_backend_register(&nvkms_backend_real_ops);
	(void)nvkms_backend_register(&nvkms_backend_fake_ops);
}

void
nvkms_registry_builtin(void)
{
	pthread_once(&builtins_once, register_builtins);
}

const nvkms_backend_ops *
nvkms_backend_select(const char *name)
{
	const nvkms_backend_ops *best = NULL;
	unsigned i;

	pthread_once(&builtins_once, register_builtins);
	for (i = 0; i < nregistered; i++) {
		if (name != NULL) {
			if (strcmp(registry[i]->name, name) == 0)
				return (registry[i]);
			continue;
		}
		if (!registry[i]->probe())
			continue;
		if (best == NULL || registry[i]->score > best->score)
			best = registry[i];
	}
	return (best);
}
