/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_init_race.c - the init-race mode of the api_test program: the
 * initialization once, under many threads at once.
 */
#include <string.h>

#include <cuda.h>
#include <pthread.h>
#include "t_shared.h"
#include "api_test_internal.h"

struct init_case {
	CUresult init;
	CUresult count_result;
	int count;
};

static void *
init_thread(void *arg)
{
	struct init_case *ic = arg;

	ic->init = cuInit(0);
	ic->count_result = cuDeviceGetCount(&ic->count);
	return (NULL);
}

int
init_race_test(void)
{
	struct init_case cases[12];
	pthread_t threads[12];
	unsigned round;
	int i;

	/* Time: O(200 * threads); Space: O(threads). */
	for (round = 0; round < 200; round++) {
		memset(cases, 0, sizeof(cases));
		/* Time: O(threads); Space: O(1). */
		for (i = 0; i < 12; i++)
			CHECK_EQ(pthread_create(&threads[i], NULL, init_thread,
			    &cases[i]), 0);
		/* Time: O(threads); Space: O(1). */
		for (i = 0; i < 12; i++) {
			CHECK_EQ(pthread_join(threads[i], NULL), 0);
			CHECK_EQ(cases[i].init, CUDA_SUCCESS);
			CHECK_EQ(cases[i].count_result, CUDA_SUCCESS);
			CHECK_EQ(cases[i].count, 2);
		}
	}
	return (t_done("api concurrent cuInit and count, 200 rounds"));
}
