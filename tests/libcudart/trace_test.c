/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * trace_test.c - the trace of the runtime, compiled with cudart_trace.c
 * alone.  Mode "threads" has several threads write events with long names
 * to the trace the environment names; the caller checks that every line is
 * one whole JSON object.  Mode "sticky" points the trace at a file in a
 * directory that is not there, writes an event, makes the directory and
 * writes another: the trace must stay off, so the file must not appear.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cudart_internal.h"

#define TRACE_THREADS 4
#define TRACE_EVENTS 2000
#define TRACE_NAME_LENGTH 300
#define TRACE_EXIT_BAD 1
#define TRACE_EXIT_USAGE 2

static void *
writer(void *arg)
{
	char name[TRACE_NAME_LENGTH + 1];
	int i;

	memset(name, 'a' + (int)(intptr_t)arg, TRACE_NAME_LENGTH);
	name[TRACE_NAME_LENGTH] = '\0';
	for (i = 0; i < TRACE_EVENTS; i++) {
		cudart_trace_function("register_function", name, 1);
		cudart_trace_launch(i);
	}
	return (NULL);
}

static int
run_threads(void)
{
	pthread_t threads[TRACE_THREADS];
	intptr_t i;

	for (i = 0; i < TRACE_THREADS; i++)
		if (pthread_create(&threads[i], NULL, writer, (void *)i) != 0)
			return (TRACE_EXIT_BAD);
	for (i = 0; i < TRACE_THREADS; i++)
		(void)pthread_join(threads[i], NULL);
	return (0);
}

/* argv[2] is the directory that is not there; argv[3] the file in it. */
static int
run_sticky(const char *directory, const char *file)
{
	cudart_trace_launch(1);
	if (mkdir(directory, 0700) != 0)
		return (TRACE_EXIT_BAD);
	cudart_trace_launch(2);
	return (access(file, F_OK) == 0 ? TRACE_EXIT_BAD : 0);
}

int
main(int argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "threads") == 0)
		return (run_threads());
	if (argc == 4 && strcmp(argv[1], "sticky") == 0)
		return (run_sticky(argv[2], argv[3]));
	return (TRACE_EXIT_USAGE);
}
