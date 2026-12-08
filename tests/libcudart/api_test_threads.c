/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_threads.c - the_error_state_of_two_threads
 */
struct thread_case {
	const char *name;
	cudaError_t expected;
	int failed;
};

static void *
failing_thread(void *argument)
{
	struct thread_case *test = argument;

	/* A failure of this thread is its own. */
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	CHECK_EQ(cudaSetDevice(9), cudaErrorInvalidDevice);
	/* The reason of the failure is there before the error is read. */
	CHECK(cudaNativeLastFailureReason() != NULL);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidDevice);
	/* The error is read once: the read clears it. */
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	/* The reason goes with the error. */
	CHECK(cudaNativeLastFailureReason() == NULL);
	/* The peek leaves it where it is. */
	CHECK_EQ(cudaSetDevice(9), cudaErrorInvalidDevice);
	CHECK_EQ(cudaPeekAtLastError(), cudaErrorInvalidDevice);
	CHECK_EQ(cudaPeekAtLastError(), cudaErrorInvalidDevice);
	CHECK(cudaNativeLastFailureReason() != NULL);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidDevice);
	test->failed = 1;
	return (NULL);
}

static void *
clean_thread(void *argument)
{
	struct thread_case *test = argument;

	/* The failure of the other thread is not this thread's error. */
	CHECK_EQ(cudaPeekAtLastError(), cudaSuccess);
	CHECK(cudaNativeLastFailureReason() == NULL);
	/* A successful call does not clear the error of the thread either. */
	CHECK_EQ(cudaGetDeviceCount(NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidValue);
	test->failed = 1;
	return (NULL);
}

static int
thread_errors_mode(int argc, char **argv)
{
	struct thread_case failing = { "failing", cudaErrorInvalidDevice, 0 };
	struct thread_case clean = { "clean", cudaSuccess, 0 };
	pthread_t one, two;

	(void)argc;
	(void)argv;

	/* The error of this thread is the one of the last failing call. */
	CHECK_EQ(cudaSetDevice(9), cudaErrorInvalidDevice);
	CHECK_EQ(cudaPeekAtLastError(), cudaErrorInvalidDevice);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidDevice);
	CHECK_EQ(cudaPeekAtLastError(), cudaSuccess);

	CHECK_EQ(pthread_create(&one, NULL, failing_thread, &failing), 0);
	CHECK_EQ(pthread_create(&two, NULL, clean_thread, &clean), 0);
	CHECK_EQ(pthread_join(one, NULL), 0);
	CHECK_EQ(pthread_join(two, NULL), 0);
	CHECK_EQ(failing.failed, 1);
	CHECK_EQ(clean.failed, 1);

	return (t_done("thread-errors"));
}
