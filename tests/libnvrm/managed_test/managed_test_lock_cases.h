/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_lock_cases.h - 3 test cases: snap_lock_order,
 * pin_holds_destroy, pin_nomem of managed_test.  A walk of the client's
 * channels that asks each for its status holds no lock of the client (a
 * submit holds the channel's lock and takes the client's message lock, so the
 * reverse order deadlocks), and holds the channels so that none is destroyed
 * under it.  Included by managed_test.c, in order; not a file of its own.
 */

enum { LOCK_NAP_NS = 50000000, LOCK_ALARM_SECONDS = 10, LOCK_SNAP_ALLOCS = 8 };

static volatile int lock_held, lock_done;

/* A submit in flight: the channel's lock, then the message lock. */
static void *
lock_submitter(void *arg)
{
	nvrm_chan *ch = arg;
	struct timespec nap = { 0, LOCK_NAP_NS };

	(void)pthread_mutex_lock(&ch->lock);
	__atomic_store_n(&lock_held, 1, __ATOMIC_SEQ_CST);
	nanosleep(&nap, NULL);
	(void)pthread_mutex_lock(&ch->cl->errlock);
	(void)pthread_mutex_unlock(&ch->cl->errlock);
	(void)pthread_mutex_unlock(&ch->lock);
	return (NULL);
}

static void
test_snap_lock_order(void)
{
	struct timespec nap = { 0, LOCK_NAP_NS / 10 };
	nvrm_managed_snap *s;
	pthread_t t;
	nvrm_chan *ch;

	setup(1);
	ch = make_chan(clients[0]);
	lock_held = 0;
	CHECK_EQ(pthread_create(&t, NULL, lock_submitter, ch), 0);
	while (!__atomic_load_n(&lock_held, __ATOMIC_SEQ_CST))
		nanosleep(&nap, NULL);
	(void)alarm(LOCK_ALARM_SECONDS);	/* a deadlock is a failure */
	s = nvrm_managed_snap_take(clients[0]);
	(void)alarm(0);
	CHECK(s != NULL);
	CHECK_EQ(pthread_join(t, NULL), 0);
	nvrm_managed_snap_free(s);
	nvrm_chan_destroy(ch);
	teardown();
}

static void *
lock_destroyer(void *arg)
{
	nvrm_chan_destroy(arg);
	__atomic_store_n(&lock_done, 1, __ATOMIC_SEQ_CST);
	return (NULL);
}

/* A channel a walker holds is not destroyed until the walker lets go. */
static void
test_pin_holds_destroy(void)
{
	struct timespec nap = { 0, LOCK_NAP_NS };
	nvrm_chan **v;
	unsigned n;
	pthread_t t;
	nvrm_chan *ch;

	setup(1);
	ch = make_chan(clients[0]);
	CHECK_EQ(nvrm_chan_pin_all(clients[0], &v, &n), NVRM_OK);
	CHECK_EQ(n, 1);
	CHECK(v[0] == ch);
	lock_done = 0;
	CHECK_EQ(pthread_create(&t, NULL, lock_destroyer, ch), 0);
	nanosleep(&nap, NULL);
	nanosleep(&nap, NULL);
	CHECK_EQ(__atomic_load_n(&lock_done, __ATOMIC_SEQ_CST), 0);
	nvrm_chan_unpin_all(v, n);
	CHECK_EQ(pthread_join(t, NULL), 0);
	CHECK_EQ(__atomic_load_n(&lock_done, __ATOMIC_SEQ_CST), 1);
	teardown();
}

/* A thread that holds channels and destroys one would wait for itself: the
 * destroy refuses, with a message, and the channel stays. */
static void
test_pin_self_destroy(void)
{
	nvrm_chan **v;
	unsigned n;
	nvrm_chan *ch;

	setup(1);
	ch = make_chan(clients[0]);
	CHECK_EQ(nvrm_chan_pin_all(clients[0], &v, &n), NVRM_OK);
	(void)alarm(LOCK_ALARM_SECONDS);	/* a wait for itself is a failure */
	nvrm_chan_destroy(ch);
	(void)alarm(0);
	CHECK(strstr(nvrm_client_errmsg(clients[0]), "wait for itself") != NULL);
	CHECK(clients[0]->channels == ch);
	nvrm_chan_unpin_all(v, n);
	CHECK_EQ(nvrm_chan_pins_here(), 0);
	nvrm_chan_destroy(ch);
	CHECK(clients[0]->channels == NULL);
	teardown();
}

static void *
lock_closer(void *arg)
{
	nvrm_client_close(arg);
	__atomic_store_n(&lock_done, 1, __ATOMIC_SEQ_CST);
	return (NULL);
}

/* The close of the client destroys a channel a walker holds: it waits for the
 * walker, and holds no lock the walker needs meanwhile (the walker's status
 * call takes the message lock). */
static void
test_close_waits_for_walker(void)
{
	struct timespec nap = { 0, LOCK_NAP_NS };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_chan **v;
	unsigned n;
	pthread_t t;

	setup(1);
	(void)make_chan(clients[0]);
	CHECK_EQ(nvrm_chan_pin_all(clients[0], &v, &n), NVRM_OK);
	lock_done = 0;
	CHECK_EQ(pthread_create(&t, NULL, lock_closer, clients[0]), 0);
	nanosleep(&nap, NULL);
	CHECK_EQ(__atomic_load_n(&lock_done, __ATOMIC_SEQ_CST), 0);
	(void)alarm(LOCK_ALARM_SECONDS);	/* a hang is a failure */
	CHECK_EQ(nvrm_chan_status_get(v[0], &st), NVRM_OK);
	(void)alarm(0);
	nvrm_chan_unpin_all(v, n);
	CHECK_EQ(pthread_join(t, NULL), 0);
	CHECK_EQ(__atomic_load_n(&lock_done, __ATOMIC_SEQ_CST), 1);
	nclients = 0;				/* closed above */
	teardown();
}

/* No memory for the list, or for the snapshot's channel records. */
static void
test_pin_nomem(void)
{
	nvrm_managed_snap *s;
	nvrm_chan **v;
	unsigned n, k;
	nvrm_chan *ch;

	setup(1);
	ch = make_chan(clients[0]);
	calloc_calls = 0;
	calloc_fail_at = 1;
	CHECK_EQ(nvrm_chan_pin_all(clients[0], &v, &n), NVRM_E_NOMEM);
	calloc_fail_at = 0;
	CHECK(v == NULL);
	CHECK_EQ(n, 0);
	for (k = 1; k <= LOCK_SNAP_ALLOCS; k++) {
		calloc_calls = 0;
		calloc_fail_at = (int)k;
		s = nvrm_managed_snap_take(clients[0]);
		calloc_fail_at = 0;
		nvrm_managed_snap_free(s);
	}
	nvrm_chan_destroy(ch);
	teardown();
}
