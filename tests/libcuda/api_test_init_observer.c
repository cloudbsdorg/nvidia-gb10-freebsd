/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_init_observer.c - the init-observer mode of the api_test
 * program: a reader of the device count that runs while the first
 * initialization runs.
 */
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include <pthread.h>
#include "t_shared.h"
#include "api_test_internal.h"

struct observer_case {
	CUresult first_result;
	CUresult init_result;
	CUresult observed_result;
	int first_count;
	int observed_count;
	int observations;
};

static pthread_mutex_t observer_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t observer_cond = PTHREAD_COND_INITIALIZER;
static int observer_ready;

static void *
observer_init_thread(void *arg)
{
	struct observer_case *observer = arg;

	pthread_mutex_lock(&observer_lock);
	/* Time: O(observer startup wait); Space: O(1). */
	while (!observer_ready)
		pthread_cond_wait(&observer_cond, &observer_lock);
	pthread_mutex_unlock(&observer_lock);
	observer->init_result = cuInit(0);
	return (NULL);
}

static void *
observer_count_thread(void *arg)
{
	struct observer_case *observer = arg;

	observer->first_count = -1;
	observer->first_result = cuDeviceGetCount(&observer->first_count);
	observer->observed_result = observer->first_result;
	observer->observed_count = observer->first_count;
	observer->observations = 1;
	pthread_mutex_lock(&observer_lock);
	observer_ready = 1;
	pthread_cond_signal(&observer_cond);
	pthread_mutex_unlock(&observer_lock);
	/* Time: O(initialization wait); Space: O(1). */
	while (observer->observed_result == CUDA_ERROR_NOT_INITIALIZED) {
		observer->observations++;
		observer->observed_result =
		    cuDeviceGetCount(&observer->observed_count);
	}
	return (NULL);
}

int
init_observer_test(void)
{
	struct observer_case observer;
	const char *backend = getenv("CUDA_NATIVE_BACKEND");
	CUresult expected = backend != NULL && strcmp(backend, "nvrm") == 0 ?
	    CUDA_ERROR_NOT_SUPPORTED : CUDA_SUCCESS;
	pthread_t initializer, reader;

	memset(&observer, 0, sizeof(observer));
	observer_ready = 0;
	CHECK_EQ(pthread_create(&reader, NULL, observer_count_thread,
	    &observer), 0);
	CHECK_EQ(pthread_create(&initializer, NULL, observer_init_thread,
	    &observer), 0);
	CHECK_EQ(pthread_join(initializer, NULL), 0);
	CHECK_EQ(pthread_join(reader, NULL), 0);
	CHECK_EQ(observer.first_result, CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(observer.first_count, -1);
	CHECK_EQ(observer.init_result, expected);
	CHECK(observer.observations > 0);
	CHECK_EQ(observer.observed_result, expected);
	CHECK_EQ(observer.observed_count,
	    expected == CUDA_SUCCESS ? 2 : -1);
	return (t_done("api initialization observer"));
}
