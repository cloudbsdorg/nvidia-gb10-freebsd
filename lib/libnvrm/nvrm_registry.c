/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_registry.c - the backend registry: registration, the built-in providers
 *   and the selection by name.
 */

#include <string.h>

#include "nvrm_core_priv.h"

/* ---- registry ---------------------------------------------------------- */

#define MAX_BACKENDS	8

static const nvrm_backend_ops *registry[MAX_BACKENDS];
static unsigned nregistered;
/* The built-in providers are registered once, by the first select, however
 * many threads race to it (pthread_once: libnvrm links libthr for this). */
static pthread_once_t builtins_once = PTHREAD_ONCE_INIT;
int (*nvrm_issetugid_hook)(void);
void (*nvrm_registry_pause_hook)(void);

int
nvrm_backend_register(const nvrm_backend_ops *ops)
{
	if (nregistered == MAX_BACKENDS)
		return (NVRM_E_INVAL);
	registry[nregistered++] = ops;
	return (NVRM_OK);
}

static void
register_builtins(void)
{
	nvrm_backend_register(&nvrm_backend_rm_ops);
	if (nvrm_registry_pause_hook != NULL)
		nvrm_registry_pause_hook();	/* tests: widen the race window */
	nvrm_backend_register(&nvrm_backend_fake_ops);
}

/* Tests: drop every provider.  The lazy registration is spent first, so a
 * reset registry stays empty until it is filled. */
void
nvrm_registry_reset(void)
{
	pthread_once(&builtins_once, register_builtins);
	nregistered = 0;
}

/* Tests: exactly the two built-in providers. */
void
nvrm_registry_builtin(void)
{
	nvrm_registry_reset();
	register_builtins();
}

unsigned
nvrm_registry_count(void)
{
	return (nregistered);
}

const nvrm_backend_ops *
nvrm_backend_select(const char *name)
{
	const nvrm_backend_ops *best = NULL;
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
