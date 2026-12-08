/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_provider_race.c - the provider-race mode of the api_test
 * program: the provider that is in use, read while the first initialization
 * runs.
 */
#include <string.h>

#include <cuda.h>
#include <pthread.h>
#include "t_shared.h"
#include "api_test_internal.h"

/* The provider that is in use, read while the first initialization runs.
 * The getter and the selection of the provider must not race: the answer is
 * either no provider or a registered one, and the thread sanitizer of the
 * build sees no race between the reader and the initialization. */
#define PROVIDER_RACE_MAX_READS 20000000

struct provider_race_case {
	CUresult init_result;
	int observations;
	int unknown;
};

static pthread_mutex_t provider_race_lock = PTHREAD_MUTEX_INITIALIZER;
static int provider_race_done;

static void *
provider_race_init_thread(void *arg)
{
	struct provider_race_case *race = arg;

	race->init_result = cuInit(0);
	/* The initialization is over: the reader may stop.  The flag is
	 * written under the lock, so the reader and this thread do not race
	 * over it either. */
	pthread_mutex_lock(&provider_race_lock);
	provider_race_done = 1;
	pthread_mutex_unlock(&provider_race_lock);
	return (NULL);
}

static void *
provider_race_reader_thread(void *arg)
{
	struct provider_race_case *race = arg;
	const char *name;
	int i, done;

	/* Time: O(reads); Space: O(1). */
	for (i = 0; i < PROVIDER_RACE_MAX_READS; i++) {
		name = cudaNativeProviderInUse();
		if (name != NULL) {
			race->observations++;
			/* The answer names a provider the library knows:
			 * a name that the library does not know would be
			 * a torn or a stale answer. */
			if (!cudaNativeProviderKnown(name))
				race->unknown++;
		}
		/* The reader stops when the initialization is over, so the
		 * two threads are in flight together.  The flag is read
		 * under the lock. */
		if ((i & 63) == 0) {
			pthread_mutex_lock(&provider_race_lock);
			done = provider_race_done;
			pthread_mutex_unlock(&provider_race_lock);
			if (done)
				break;
		}
	}
	return (NULL);
}

int
provider_race_test(void)
{
	struct provider_race_case race;
	pthread_t initializer, reader;
	const char *name;

	memset(&race, 0, sizeof(race));
	provider_race_done = 0;
	/* The reader reads first: it is reading while the initialization
	 * selects the provider and publishes it. */
	CHECK_EQ(pthread_create(&reader, NULL, provider_race_reader_thread,
	    &race), 0);
	CHECK_EQ(pthread_create(&initializer, NULL, provider_race_init_thread,
	    &race), 0);
	CHECK_EQ(pthread_join(initializer, NULL), 0);
	CHECK_EQ(pthread_join(reader, NULL), 0);
	CHECK_EQ(race.init_result, CUDA_SUCCESS);
	/* Every answer of the reader was a provider the library knows. */
	CHECK_EQ(race.unknown, 0);
	CHECK(race.observations > 0);
	/* The provider that is in use after the initialization is the one
	 * the registry selected. */
	name = cudaNativeProviderInUse();
	CHECK(name != NULL);
	if (name != NULL)
		CHECK(cudaNativeProviderKnown(name));
	return (t_done("api provider in use under a concurrent initialization"));
}
