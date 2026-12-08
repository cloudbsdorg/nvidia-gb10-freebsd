/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_init_stress.c - the init-stress mode of the api_test program:
 * many threads call cuInit and cuDeviceGetCount at once, round after round,
 * every round in a child process of its own.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cuda.h>
#include <pthread.h>
#include "t_shared.h"
#include "api_test_internal.h"

/* Many threads call cuInit and cuDeviceGetCount at once, again and again.
 * Every thread must see the same device count: the registry data is
 * published before a reader can see that the initialization completed.
 * Every round runs in a child process, so every round initializes a
 * registry of its own: the registry of one process is initialized once, and
 * a second round in the same process would only call the completed one. */
#define INIT_STRESS_THREADS 32
#define INIT_STRESS_ROUNDS 200

struct stress_case {
	CUresult init;
	CUresult count_result;
	int count;
	int index;
};

/* A test-only switch: it makes one thread of a round see a device count that
 * the other threads do not see.  The round fails, and the failure has to
 * reach the parent through the exit status of the child: a child that exits
 * with the status of success hides the failure. */
static int
stress_count_disturbed(void)
{
	const char *value = getenv("CUDA_NATIVE_TEST_STRESS_DISTURB");

	return (value != NULL && *value != '\0');
}

static void *
stress_thread(void *arg)
{
	struct stress_case *sc = arg;

	sc->init = cuInit(0);
	sc->count_result = cuDeviceGetCount(&sc->count);
	if (stress_count_disturbed() && sc->index == 0 && sc->count > 0)
		sc->count++;
	return (NULL);
}

/* One round: the threads call cuInit at once and must all see the same
 * device count, and that count must be the number of devices the selection
 * names.  The round counts the threads that saw another count and returns
 * that number: the result of the round is a fact of the round itself and
 * does not depend on the counter of the checks of the framework, so a
 * child process can report it in its exit status. */
static int
stress_round(void)
{
	struct stress_case cases[INIT_STRESS_THREADS];
	pthread_t threads[INIT_STRESS_THREADS];
	int i, first, mismatched = 0;

	memset(cases, 0, sizeof(cases));
	/* Time: O(threads); Space: O(1). */
	for (i = 0; i < INIT_STRESS_THREADS; i++) {
		cases[i].index = i;
		CHECK_EQ(pthread_create(&threads[i], NULL, stress_thread,
		    &cases[i]), 0);
	}
	first = -1;
	/* Time: O(threads); Space: O(1). */
	for (i = 0; i < INIT_STRESS_THREADS; i++) {
		CHECK_EQ(pthread_join(threads[i], NULL), 0);
		CHECK_EQ(cases[i].init, CUDA_SUCCESS);
		CHECK_EQ(cases[i].count_result, CUDA_SUCCESS);
		if (first == -1)
			first = cases[i].count;
		/* Every thread sees the same device count, and that count
		 * is the number of the devices the selection names. */
		if (cases[i].count != first || cases[i].count != 2)
			mismatched++;
	}
	return (mismatched);
}

int
init_stress_test(void)
{
	unsigned round;
	pid_t pid;
	int status, rc;

	/* Time: O(rounds * threads); Space: O(threads). */
	for (round = 0; round < INIT_STRESS_ROUNDS; round++) {
		/* A child process has a registry of its own, so this round
		 * initializes it for the first time. */
		pid = fork();
		if (pid < 0) {
			CHECK(pid >= 0);
			break;
		}
		if (pid == 0) {
			/* The registry of this process was never
			 * initialized: the reason says so before the
			 * first cuInit. */
			CHECK_EQ(cudaNativeInitFailureReason(),
			    CUDA_NATIVE_INIT_NOT_ATTEMPTED);
			/* The child has its own checks and its own failure
			 * count: the parent sees only the exit status, so
			 * a failure of the child has to be in it.  The result
			 * of the round is checked, and the check is the one
			 * source of the failure: it counts the failure, so
			 * the exit status reads the count of the checks
			 * and nothing else. */
			rc = stress_round();
			CHECK_EQ(rc, 0);
			fflush(NULL);
			_exit(t_fails == 0 ? 0 : 1);
		}
		CHECK_EQ(waitpid(pid, &status, 0), pid);
		CHECK(WIFEXITED(status));
		CHECK(!WIFSIGNALED(status));
		CHECK_EQ(WEXITSTATUS(status), 0);
	}
	return (t_done("api concurrent cuInit and count, 32 threads, 200 rounds"));
}
