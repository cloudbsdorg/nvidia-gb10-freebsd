/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvidia_seat_watch_harness.c - user-space harness for the seat watch
 * registry of nvidia-modeset.ko (driver/core/seat/nv_seat_watch.h, Track
 * #2375).  The real header is compiled against a fake of the shared-
 * exclusive lock that counts its holders, so the harness sees that the
 * callbacks run under the shared lock and registration under the exclusive
 * one.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/sx.h>

static int fake_sx_xlocks;
static int fake_sx_slocks;

void
fake_sx_init(struct sx *s, const char *name)
{
	s->shared = 0;
	s->exclusive = 0;
	s->destroyed = 0;
	s->name = name;
}

void
fake_sx_slock(struct sx *s)
{
	if (s->exclusive != 0) {
		fprintf(stderr, "FAIL shared lock taken while held exclusive\n");
		exit(2);
	}
	s->shared++;
	fake_sx_slocks++;
}

void
fake_sx_sunlock(struct sx *s)
{
	s->shared--;
}

void
fake_sx_xlock(struct sx *s)
{
	if (s->exclusive != 0 || s->shared != 0) {
		fprintf(stderr, "FAIL exclusive lock taken while held\n");
		exit(2);
	}
	s->exclusive = 1;
	fake_sx_xlocks++;
}

void
fake_sx_xunlock(struct sx *s)
{
	s->exclusive = 0;
}

void
fake_sx_destroy(struct sx *s)
{
	s->destroyed = 1;
}

#include "nv_seat_watch.h"

static int failures;
static int checks;

#define CHECK(cond, msg) do {						\
	checks++;							\
	if (!(cond)) {							\
		fprintf(stderr, "FAIL line %d: %s\n", __LINE__, msg);	\
		failures++;						\
	}								\
} while (0)

#define NOTICE_EPOCH 7u	/* the epoch the harness gives the revoke */
#define WATCHERS_TESTED	(NV_SEAT_WATCH_MAX + 2)

static int calls[WATCHERS_TESTED];
static int calls_under_shared_lock;
static int calls_under_exclusive_lock;

static unsigned int last_epoch_seen;

static void
revoked(void *data, unsigned int epoch)
{
	int *slot = data;

	last_epoch_seen = epoch;

	(*slot)++;
	if (nv_seat_watch_lock.shared > 0)
		calls_under_shared_lock++;
	if (nv_seat_watch_lock.exclusive != 0)
		calls_under_exclusive_lock++;
}

int
main(void)
{
	int i;

	nv_seat_watch_init();

	/* nobody registered: a revoke is told to nobody */
	nv_seat_watch_notify_revoked(NOTICE_EPOCH);
	CHECK(calls[0] == 0, "no callback before one is registered");

	/* one watcher is called once per revoke, with its data */
	CHECK(nv_seat_watch_set(revoked, &calls[0]) == 0, "register the first");
	nv_seat_watch_notify_revoked(NOTICE_EPOCH);
	CHECK(calls[0] == 1, "one revoke, one call");
	CHECK(last_epoch_seen == NOTICE_EPOCH, "the callback gets the epoch of the revoke");
	nv_seat_watch_notify_revoked(NOTICE_EPOCH);
	CHECK(calls[0] == 2, "a second revoke, a second call");
	CHECK(calls_under_shared_lock == 2, "the callback runs under the shared lock");
	CHECK(calls_under_exclusive_lock == 0, "the callback never runs under the exclusive lock");
	CHECK(nv_seat_watch_lock.shared == 0 && nv_seat_watch_lock.exclusive == 0,
	    "every lock is released after a notification");

	{
		int x = fake_sx_xlocks;
		int s = fake_sx_slocks;

		nv_seat_watch_set(NULL, &calls[WATCHERS_TESTED - 1]);
		CHECK(fake_sx_xlocks == x + 1, "a removal takes the exclusive lock once");
		nv_seat_watch_set(revoked, &calls[WATCHERS_TESTED - 1]);
		CHECK(fake_sx_xlocks == x + 2, "a registration takes the exclusive lock once");
		nv_seat_watch_set(NULL, &calls[WATCHERS_TESTED - 1]);
		nv_seat_watch_notify_revoked(NOTICE_EPOCH);
		CHECK(fake_sx_slocks == s + 1, "a notification takes the shared lock once");
		CHECK(calls[0] == 3, "the first entry is told by that notification too");
	}

	/* the same data twice is refused and does not double the call */
	CHECK(nv_seat_watch_set(revoked, &calls[0]) == EEXIST, "an entry of the same data is refused with EEXIST");
	nv_seat_watch_notify_revoked(NOTICE_EPOCH);
	CHECK(calls[0] == 4, "a refused duplicate does not call twice");

	/* removal: only that entry, and a second removal finds nothing */
	CHECK(nv_seat_watch_set(revoked, &calls[1]) == 0, "register the second");
	CHECK(nv_seat_watch_set(NULL, &calls[0]) == 0, "remove the first");
	CHECK(nv_seat_watch_set(NULL, &calls[0]) == ENOENT, "removing it again finds nothing: ENOENT");
	CHECK(nv_seat_watch_set(NULL, &calls[WATCHERS_TESTED - 1]) == ENOENT, "removing a stranger finds nothing: ENOENT");
	nv_seat_watch_notify_revoked(NOTICE_EPOCH);
	CHECK(calls[0] == 4, "a removed entry is not called");
	CHECK(calls[1] == 1, "the other entry is");
	CHECK(nv_seat_watch_set(NULL, &calls[1]) == 0, "remove the second");

	/* the registry is bounded, and a removal frees a slot */
	memset(calls, 0, sizeof(calls));
	for (i = 0; i < NV_SEAT_WATCH_MAX; i++)
		CHECK(nv_seat_watch_set(revoked, &calls[i]) == 0, "fill the registry");
	CHECK(nv_seat_watch_set(revoked, &calls[NV_SEAT_WATCH_MAX]) == ENOSPC, "a full registry refuses with ENOSPC");
	nv_seat_watch_notify_revoked(NOTICE_EPOCH);
	for (i = 0; i < NV_SEAT_WATCH_MAX; i++)
		CHECK(calls[i] == 1, "every entry is called once");
	CHECK(calls[NV_SEAT_WATCH_MAX] == 0, "the refused entry is not called");
	CHECK(nv_seat_watch_set(NULL, &calls[3]) == 0, "free one slot");
	CHECK(nv_seat_watch_set(revoked, &calls[NV_SEAT_WATCH_MAX]) == 0, "the freed slot is reused");
	for (i = 0; i < WATCHERS_TESTED; i++)
		nv_seat_watch_set(NULL, &calls[i]);

	/* a NULL callback with unknown data registers nothing */
	CHECK(nv_seat_watch_set(NULL, &calls[2]) == ENOENT, "NULL callback registers nothing");
	memset(calls, 0, sizeof(calls));
	nv_seat_watch_notify_revoked(NOTICE_EPOCH);
	CHECK(calls[2] == 0, "and calls nothing");

	nv_seat_watch_exit();
	CHECK(nv_seat_watch_lock.destroyed == 1, "the lock is destroyed at exit");

	if (failures != 0) {
		printf("seat watch harness: %d of %d checks failed\n", failures, checks);
		return 1;
	}
	printf("seat watch harness: %d checks passed\n", checks);
	return 0;
}
