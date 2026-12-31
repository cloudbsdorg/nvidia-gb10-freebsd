/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_test_pool_cases_2.h - 11 test cases: pool_slots, pool_values, pool_client_close, ... of sem_test.  Included by sem_test.c, in order; not a file of its own.
 */

static void
test_pool_slots(void)
{
	nvrm_sem_pool *pool, *other;
	nvrm_sem_slot *a, *b, *c, *d;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 2);
	other = make_pool(cl, 2);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &a), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &b), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &c), NVRM_E_NOSLOT);
	CHECK(c == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "no free slot") != NULL);
	/* a slot is a place in the table of the pool: handing one out
	 * allocates nothing, so it cannot fail for memory */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_sem_pool_alloc(other, &c), NVRM_OK);
	CHECK_EQ(calloc_calls, 0);
	fail_calloc_at(0);
	CHECK_EQ(nvrm_sem_pool_free(other, c), NVRM_OK);
	/* a slot of another pool is not a slot of this one */
	CHECK_EQ(nvrm_sem_pool_alloc(other, &d), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_free(pool, d), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "does not belong") != NULL);
	CHECK_EQ(nvrm_sem_pool_free(pool, a), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &c), NVRM_OK);
	nvrm_sem_pool_destroy(pool);
	nvrm_sem_pool_destroy(other);
	nvrm_sem_pool_destroy(NULL);
	teardown(cl);
}

static void
test_pool_values(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot, *second;
	nvrm_client *cl;
	uint64_t va, va2, value;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_OK);
	CHECK(va != 0);
	CHECK((va & 7) == 0);
	/* the next slot is the next eight bytes */
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &second), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, second, &va2), NVRM_OK);
	CHECK_EQ(va2, va + NVRM_SEM_SLOT_BYTES);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_OK);
	CHECK_EQ(value, 0);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 42), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_OK);
	CHECK_EQ(value, 42);
	/* the pool is system memory: the device's own memory is untouched */
	{
		nvrm_fake_mem_stats before, after;
		nvrm_sem_pool *syspool;

		nvrm_fake_mem_stats_get(&before);
		syspool = make_pool(cl, 4);
		nvrm_fake_mem_stats_get(&after);
		CHECK(after.sys_free < before.sys_free);
		CHECK_EQ(after.vram_free, before.vram_free);
		nvrm_sem_pool_destroy(syspool);
	}
	/* a slot of another pool is refused */
	CHECK_EQ(nvrm_sem_pool_read(pool, NULL, &value), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, NULL, &va), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_wait(pool, NULL, 1, 0), NVRM_E_INVAL);
	{
		nvrm_sem_ext ext;
		int fd = -1;

		CHECK_EQ(nvrm_sem_export(pool, NULL, &fd, &ext), NVRM_E_INVAL);
		CHECK(fd == -1);
		/* the export descriptor cannot be made */
		nvrm_fake_mem_fail(NVRM_FAKE_OP_EXPORT, 1);
		CHECK(nvrm_sem_export(pool, slot, &fd, &ext) != NVRM_OK);
		nvrm_fake_mem_fail_clear();
	}
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* The client close destroys the pools that are still live. */
static void
test_pool_client_close(void)
{
	nvrm_fake_mem_stats before, after;
	nvrm_sem_pool *pool;
	nvrm_client *cl;

	setup();
	nvrm_fake_mem_stats_get(&before);
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK(pool != NULL);
	nvrm_fake_mem_stats_get(&after);
	CHECK(after.objects > before.objects);
	CHECK(after.reservations > before.reservations);
	/* destroying a pool gives the memory and the reservation back at
	 * once, not at the close of the client */
	{
		nvrm_fake_mem_stats mid = after;
		nvrm_event *first_event = cl->events;
		nvrm_sem_pool *second = make_pool(cl, 4);

		/* the pool's event is closed with it */
		CHECK(cl->events != first_event);
		nvrm_fake_mem_stats_get(&after);
		CHECK(after.objects > mid.objects);
		nvrm_sem_pool_destroy(second);
		nvrm_fake_mem_stats_get(&after);
		CHECK_EQ(after.objects, mid.objects);
		CHECK_EQ(after.reservations, mid.reservations);
		CHECK(cl->events == first_event);
	}
	/* the client close takes the pool with it */
	nvrm_client_close(cl);
	nvrm_fake_mem_stats_get(&after);
	CHECK_EQ(after.objects, before.objects);
	CHECK_EQ(after.reservations, before.reservations);
	teardown(NULL);
}

/* ---- the wait ---------------------------------------------------------- */

static void
test_wait_already_there(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 5), NVRM_OK);
	/* the value is there: the wait ends at once */
	CHECK_EQ(nvrm_sem_wait(pool, slot, 5, 0), NVRM_OK);
	/* the compare is circular: a value below the current one is reached */
	CHECK_EQ(nvrm_sem_wait(pool, slot, 3, 0), NVRM_OK);
	/* a value above the current one is not */
	CHECK_EQ(nvrm_sem_wait(pool, slot, 7, NSEC_PER_MSEC), NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_client_errmsg(cl), "timed out") != NULL);
	/* the compare is circular: a value that wrapped around is not
	 * reached by a waiter that wants a small one */
	CHECK_EQ(nvrm_sem_signal(pool, slot, UINT64_MAX), NVRM_OK);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, NSEC_PER_MSEC), NVRM_E_TIMEOUT);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

static void
test_wait_timeout(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;
	uint64_t start, elapsed;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	start = now_ms();
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	elapsed = now_ms() - start;
	CHECK(elapsed >= 50);
	CHECK(elapsed < 5000);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* The submit and the wait: the GPU releases the slot and the waiter wakes
 * on the event, not on the slice. */
static void
test_wait_woken(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_gp_entry e;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_chan *ch;
	pthread_t tid;
	nvrm_client *cl;
	pb push;
	uint64_t va, start, elapsed;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_OK);
	CHECK_EQ(pb_make(cl, &push, NVRM_RELEASE_SEG_DWORDS), NVRM_OK);
	(void)nvrm_release_segment(push.cpu, va, 1);
	e = (nvrm_gp_entry){ .va = push.va, .dwords = NVRM_RELEASE_DWORDS };
	CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
	/* the work runs only when the test says so */
	nvrm_fake_chan_manual(1);
	step_chan = ch;
	CHECK_EQ(pthread_create(&tid, NULL, stepper, NULL), 0);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	/* the slice is long: a wake that comes from the slice would take
	 * ten seconds, and the test would not finish */
	nvrm_chan_slice_ns = 10ULL * 1000 * NSEC_PER_MSEC;
	start = now_ms();
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 5ULL * 1000 * NSEC_PER_MSEC),
	    NVRM_OK);
	elapsed = now_ms() - start;
	CHECK(elapsed < 1000);
	CHECK(pthread_join(tid, NULL) == 0);
	nvrm_chan_destroy(ch);
	pb_drop(cl, &push);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* A wake without a value releases nobody: the wait still ends at its
 * deadline. */
static void
test_wait_stale_wake(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	pthread_t tid;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	raise_client = cl;
	CHECK_EQ(pthread_create(&tid, NULL, raiser, NULL), 0);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 500 * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	CHECK(pthread_join(tid, NULL) == 0);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* A wait on a dead device is lost, not a timeout. */
static void
test_wait_device_lost(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_chan *ch;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
	/* the channel faults and nobody flushes it again */
	nvrm_fake_chan_fault(ch, 31);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 5ULL * 1000 * NSEC_PER_MSEC),
	    NVRM_E_LOST);
	CHECK(strstr(nvrm_client_errmsg(cl), "device is lost") != NULL);
	nvrm_chan_destroy(ch);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* No memory to look at the client's channels: the wait cannot tell, and runs
 * out its time as it would without the check. */
static void
test_wait_client_lost_nomem(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	calloc_fail_at = calloc_calls + 1;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50ULL * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	calloc_fail_at = 0;
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

static void
test_wait_any(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *a, *b;
	nvrm_sem_wait_req reqs[2];
	unsigned which = 99;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &a), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &b), NVRM_OK);
	reqs[0].slot = a;
	reqs[0].value = 1;
	reqs[1].slot = b;
	reqs[1].value = 2;
	/* no slot at all */
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 0, &which, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_wait_any(pool, NULL, 2, &which, 0), NVRM_E_INVAL);
	/* a slot of another pool */
	reqs[1].slot = NULL;
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 2, &which, 0), NVRM_E_INVAL);
	reqs[1].slot = b;
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 2, &which, 0), NVRM_E_TIMEOUT);
	CHECK_EQ(nvrm_sem_signal(pool, b, 2), NVRM_OK);
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 2, &which, 0), NVRM_OK);
	CHECK_EQ(which, 1);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* A wait with no spin at all: the value is read once and the wait is over. */
static void
test_wait_without_spin(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 4), NVRM_OK);
	/* the spin is empty: the first read finds the value */
	nvrm_sem_spin_iters = 0;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 4, 0), NVRM_OK);
	nvrm_sem_spin_iters = NVRM_SEM_SPIN_ITERS;
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* The value appears while the waiter is between its two reads: the waiter
 * must find it there and not sleep on. */
static nvrm_sem_pool *drain_pool;
static nvrm_sem_slot *drain_slot;

static void
signal_in_drain(nvrm_bclient *bc)
{
	(void)bc;
	CHECK_EQ(nvrm_sem_signal(drain_pool, drain_slot, 1), NVRM_OK);
}

static void
test_wait_value_in_drain(void)
{
	nvrm_client *cl;

	setup();
	cl = open_client();
	drain_pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(drain_pool, &drain_slot), NVRM_OK);
	nvrm_fake_event_drain_hook = signal_in_drain;
	CHECK_EQ(nvrm_sem_wait(drain_pool, drain_slot, 1,
	    5ULL * 1000 * NSEC_PER_MSEC), NVRM_OK);
	nvrm_fake_event_drain_hook = NULL;
	nvrm_sem_pool_destroy(drain_pool);
	teardown(cl);
}

/* A wait with no limit at all: it ends when the value arrives. */
static nvrm_sem_pool *limit_pool;
static nvrm_sem_slot *limit_slot;
static int signaller_rc;
