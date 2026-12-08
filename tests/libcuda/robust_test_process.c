/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * robust_test_process.c - what the process holds: the resources a run
 * leaves behind (the heap, the open files, the objects of the provider)
 * and the check that what is left does not grow with the number of
 * cycles.
 */
#include <sys/types.h>

#include <fcntl.h>
#include <malloc_np.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "t_shared.h"
#include "robust_test_internal.h"

/* A sanitizer replaces the allocator: its own checks stand for the heap. */
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define SANITIZED	1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define SANITIZED	1
#endif
#endif
#ifndef SANITIZED
#define SANITIZED	0
#endif

#define LEAK_N		50		/* N; the long run is 10N */
#define WARMUP		10
#define SLACK_BYTES	8192		/* what does not scale with N */

/* ---- what the process holds ------------------------------------------- */

static unsigned
open_fds(void)
{
	unsigned n = 0;
	int fd, max = getdtablesize();

	for (fd = 0; fd < max && fd < 4096; fd++)
		if (fcntl(fd, F_GETFD) != -1)
			n++;
	return (n);
}

/* Bytes the allocator holds for the program, all threads; 0 when the
 * allocator does not say (a sanitizer replaces it: its own checks apply). */
static size_t
heap_bytes(void)
{
	uint64_t epoch = 1, allocated = 0;
	size_t len = sizeof(epoch);

	mallctl("thread.tcache.flush", NULL, NULL, NULL, 0);
	if (SANITIZED || mallctl("epoch", &epoch, &len, &epoch, len) != 0)
		return (0);
	len = sizeof(allocated);
	if (mallctl("stats.allocated", &allocated, &len, NULL, 0) != 0)
		return (0);
	return ((size_t)allocated);
}

/* The growth of N and of 10N repetitions of one cycle: what is left behind
 * must not scale with the repetitions. */
void
leak_check(const char *what, void (*cycle)(void),
    unsigned (*held)(void))
{
	size_t h0, h1, h2;
	unsigned f0, f1, f2, o0, o1, o2, i;

	ROBUST_TEST_T_DONE_IS_USED();
	for (i = 0; i < WARMUP; i++)
		cycle();
	h0 = heap_bytes();
	f0 = open_fds();
	o0 = held != NULL ? held() : 0;
	for (i = 0; i < LEAK_N; i++)
		cycle();
	h1 = heap_bytes();
	f1 = open_fds();
	o1 = held != NULL ? held() : 0;
	for (i = 0; i < 9 * LEAK_N; i++)
		cycle();
	h2 = heap_bytes();
	f2 = open_fds();
	o2 = held != NULL ? held() : 0;
	printf("leak %s: heap +%zd after N, +%zd after 10N; fds %u %u %u; "
	    "objects %u %u %u\n", what, (ssize_t)(h1 - h0), (ssize_t)(h2 - h0),
	    f0, f1, f2, o0, o1, o2);
	/* the 10N run holds no more than the N run (plus what does not
	 * scale), and a bounded heap does not grow past N */
	CHECK(h2 <= h1 + SLACK_BYTES);
	CHECK_EQ(f1, f0);
	CHECK_EQ(f2, f0);
	CHECK_EQ(o1, o0);
	CHECK_EQ(o2, o0);
}

/* The counters of the leak check can move: a leak of 1 MiB shows. */
void
leak_counters_work(void)
{
	size_t before = heap_bytes(), during;
	unsigned fds = open_fds();
	void *leak = malloc(1 << 20);
	int fd = open("/dev/null", O_RDONLY);

	memset(leak, 1, 1 << 20);
	during = heap_bytes();
	if (before != 0)
		CHECK(during >= before + (1 << 20));
	CHECK_EQ(open_fds(), fds + 1);
	close(fd);
	free(leak);
}
