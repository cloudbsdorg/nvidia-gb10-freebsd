/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registry, the providers: the table of the providers the library knows,
 * the lookups by name, the advice for a provider that needs the native
 * library, and the provider the registry selected.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_registry_internal.h"

/* The provider the registry selected, published for the readers that ask
 * which provider is in use.  The publication is atomic: a reader that asks
 * while the first initialization runs sees either no provider or the one
 * that was selected, and never a pointer that is written under it.  The
 * provider is a static object, so the pointer is the whole of the answer. */
static _Atomic(const cuda_provider *) registry_provider =
    ATOMIC_VAR_INIT(NULL);

static const cuda_provider *const providers[] = {
	&cuda_fake_provider,
	&cuda_nvrm_provider
};

const cuda_provider *
cuda_registry_provider_find(const char *backend)
{
	size_t i;

	if (backend == NULL)
		return (NULL);
	/* Time: O(providers * backend length); Space: O(1). */
	for (i = 0; i < sizeof(providers) / sizeof(providers[0]); i++)
		if (strcmp(backend, providers[i]->backend) == 0)
			return (providers[i]);
	return (NULL);
}

/* One fact about a provider: it takes the fake profiles when it is the
 * synthetic kind and it applies a selection.  The capability the library
 * reports and the selection the registry applies are read from this one
 * predicate, so a provider that cannot apply a selection cannot be
 * advertised as one that takes profiles. */
int
cuda_registry_provider_takes_profiles(const cuda_provider *provider)
{
	return (provider != NULL &&
	    provider->kind == CUDA_PROVIDER_SYNTHETIC &&
	    provider->select != NULL);
}

/* The provider that takes the fake profiles, if there is one.  The advice of
 * the library names such a provider, so it names one that can serve
 * synthetic devices. */
static const cuda_provider *
provider_taking_profiles(void)
{
	size_t i;

	/* Time: O(providers); Space: O(1). */
	for (i = 0; i < sizeof(providers) / sizeof(providers[0]); i++)
		if (cuda_registry_provider_takes_profiles(providers[i]))
			return (providers[i]);
	return (NULL);
}

int
cudaNativeProviderKnown(const char *name)
{
	return (cuda_registry_provider_find(name) != NULL);
}

unsigned
cudaNativeProviderCount(void)
{
	return (sizeof(providers) / sizeof(providers[0]));
}

const char *
cudaNativeProviderName(unsigned index)
{
	if (index >= sizeof(providers) / sizeof(providers[0]))
		return (NULL);
	return (providers[index]->backend);
}

/* The library knows which provider takes the fake profiles, so a caller does
 * not have to know the provider names to find out.  The predicate is the one
 * fact about a provider: the registry applies the profile selection under
 * the same fact, so the advertised capability and the behavior cannot
 * disagree. */
int
cudaNativeProviderTakesFakeProfiles(const char *name)
{
	return (cuda_registry_provider_takes_profiles(
	    cuda_registry_provider_find(name)));
}

/* The provider the registry selected: the one that is in use.  It is the
 * answer of the library and not a name read from the environment: the
 * registry resolved the environment to this provider, and a caller that
 * asks for advice about a failure needs the provider that failed.  The
 * answer is null before the first initialization attempt and after an
 * attempt that named no registered provider. */
const char *
cudaNativeProviderInUse(void)
{
	const cuda_provider *provider;

	/* The provider is read once, with an acquire load that pairs with the
	 * release store of the selection: the reader sees the provider the
	 * registry selected, and never a pointer that is written under it. */
	provider = atomic_load_explicit(&registry_provider,
	    memory_order_acquire);
	return (provider != NULL ? provider->backend : NULL);
}

/* The library's advice for a provider whose discovery needs something this
 * process does not have.  The text names the provider and the one to use
 * instead, so a caller does not have to know the provider names to write
 * it.  The advice is written whole or not at all: a buffer that cannot hold
 * all of it gets nothing, so a caller never reads a truncated remedy as if
 * it were the whole one. */
int
cudaNativeProviderHint(const char *name, char *buffer, size_t size)
{
	const cuda_provider *provider, *fallback;
	char advice[256];
	int length;

	if (buffer == NULL || size == 0)
		return (0);
	provider = cuda_registry_provider_find(name);
	if (provider == NULL || provider->kind != CUDA_PROVIDER_NATIVE)
		return (0);
	fallback = provider_taking_profiles();
	if (fallback == NULL)
		return (0);
	length = snprintf(advice, sizeof(advice),
	    "the %s provider needs the native library and the driver; set "
	    "CUDA_NATIVE_BACKEND=%s for synthetic devices", provider->backend,
	    fallback->backend);
	if (length < 0 || (size_t)length >= sizeof(advice))
		return (0);
	/* The caller's buffer holds the whole advice or nothing at all. */
	if (size <= (size_t)length)
		return (0);
	memcpy(buffer, advice, (size_t)length + 1);
	return (1);
}

void
cuda_registry_provider_publish(const cuda_provider *provider)
{
	/* The release store pairs with the acquire load of the getter. */
	atomic_store_explicit(&registry_provider, provider,
	    memory_order_release);
}
