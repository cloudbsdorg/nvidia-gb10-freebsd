/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_test_fork_cases.h - 5 test cases: fork_child_release, import_peer_lengths, event_null_and_dead, ... of sem_test.  Included by sem_test.c, in order; not a file of its own.
 */

/* A fork child holds a semaphore pool and a channel whose destroy was
 * refused: closing the client forgets both locally and calls the device for
 * nothing. */
static void
test_fork_child_release(void)
{
	nvrm_backend_ops be = nvrm_backend_fake_ops;
	nvrm_chan_ops co = nvrm_fake_chan_ops;
	nvrm_mem_ops mo = nvrm_fake_mem_ops;
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_chan *ch;
	nvrm_client *cl;

	setup();
	cl = open_client();
	co.destroy = fork_chan_destroy;
	co.quiesce = fork_chan_quiesce;
	co.forget = fork_chan_forget;
	be.chan = &co;
	mo.mem_free = fork_mem_free;
	mo.unmap_gpu = fork_unmap_gpu;
	mo.unmap_cpu = fork_unmap_cpu;
	mo.va_release = fork_va_release;
	cl->ops = &be;
	cl->mops = &mo;
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
	destroy_refused = 1;
	nvrm_chan_destroy(ch);
	destroy_refused = 0;
	device_calls = 0;
	quiesce_calls = 0;
	forget_calls = 0;
	nvrm_getpid_hook = other_pid;
	nvrm_client_close(cl);
	nvrm_getpid_hook = NULL;
	CHECK_EQ(device_calls, 0);
	CHECK_EQ(quiesce_calls, 0);
	CHECK_EQ(forget_calls, 1);
	CHECK_EQ(nvrm_fake_chan_count(), 0);
	/* the pool went with the client: its handle is not alive any more */
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, (uint64_t[1]){ 0 }), NVRM_E_INVAL);
	teardown(NULL);
}

/* ---- peer input, NULL, dead handles ------- */

/* A peer's descriptor is untrusted: its pool size is checked against the
 * memory that was imported, and the slot count is capped like the creator's
 * own.  The honest descriptor at the edge of the memory still imports. */
static void
test_import_peer_lengths(void)
{
	nvrm_sem_pool *pool, *imported = NULL;
	nvrm_sem_slot *slot, *islot = NULL;
	nvrm_sem_ext ext, bad;
	nvrm_client *cl, *cl2;
	uint64_t value = 1;
	int fd = -1;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
	cl2 = open_client();
	/* more than the memory holds: 16 MiB of slots over one page */
	bad = ext;
	bad.pool_bytes = 16ULL * 1024 * 1024;
	bad.slot = 1000000;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	CHECK(imported == NULL && islot == NULL);
	/* one slot more than the page holds */
	bad = ext;
	bad.pool_bytes = TEST_PAGE_BYTES + NVRM_SEM_SLOT_BYTES;
	bad.slot = (unsigned)(TEST_PAGE_BYTES / NVRM_SEM_SLOT_BYTES);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	/* a size that does not fit the slot count of a 32-bit word */
	bad = ext;
	bad.pool_bytes = 0xfffffffffffffff8ULL;
	bad.slot = 0;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad.pool_bytes = (1ULL << 32) * NVRM_SEM_SLOT_BYTES;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	/* more slots than a pool may have, even when the memory is there */
	bad = ext;
	bad.pool_bytes = ((uint64_t)NVRM_SEM_SLOTS_MAX + 1) * NVRM_SEM_SLOT_BYTES;
	bad.slot = 0;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl2), "pool size") != NULL);
	/* more than the memory holds, with the memory named in the message */
	bad = ext;
	bad.pool_bytes = 2 * TEST_PAGE_BYTES;
	bad.slot = 0;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl2), "the imported memory holds") != NULL);
	/* the last slot of the memory is fine, and it reads */
	bad = ext;
	bad.pool_bytes = TEST_PAGE_BYTES;
	bad.slot = (unsigned)(TEST_PAGE_BYTES / NVRM_SEM_SLOT_BYTES) - 1;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(imported, islot, &value), NVRM_OK);
	CHECK_EQ(value, 0);
	CHECK_EQ(nvrm_sem_signal(imported, islot, 3), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(imported, islot, &value), NVRM_OK);
	CHECK_EQ(value, 3);
	close(fd);
	/* a memory that is big enough for more slots than a pool may have:
	 * the descriptor is held to the cap of a pool of our own, and the
	 * cap itself is the edge that still imports */
	{
		nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM,
		    .bytes = TEST_BIG_BYTES };
		nvrm_mem *big = NULL;
		int bigfd = -1;

		CHECK_EQ(nvrm_mem_alloc(cl, &mp, &big), NVRM_OK);
		CHECK_EQ(nvrm_mem_export_fd(big, &bigfd), NVRM_OK);
		bad = ext;
		bad.pool_bytes = ((uint64_t)NVRM_SEM_SLOTS_MAX + 1) *
		    NVRM_SEM_SLOT_BYTES;
		bad.slot = 0;
		CHECK_EQ(nvrm_sem_import(cl2, bigfd, &bad, &imported, &islot),
		    NVRM_E_INVAL);
		CHECK(strstr(nvrm_client_errmsg(cl2), "pool size") != NULL);
		bad.pool_bytes = (uint64_t)NVRM_SEM_SLOTS_MAX *
		    NVRM_SEM_SLOT_BYTES;
		bad.slot = NVRM_SEM_SLOTS_MAX - 1;
		CHECK_EQ(nvrm_sem_import(cl2, bigfd, &bad, &imported, &islot),
		    NVRM_OK);
		CHECK_EQ(nvrm_sem_pool_read(imported, islot, &value), NVRM_OK);
		close(bigfd);
		nvrm_mem_free(big);
	}
	nvrm_client_close(cl2);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* NULL where a call returns something is an error, never a crash; a closed
 * event is refused by every call that names it. */
static void
test_event_null_and_dead(void)
{
	nvrm_event *ev = NULL;
	nvrm_client *cl;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "somewhere to be returned") != NULL);
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK(nvrm_event_fd(ev) >= 0);
	CHECK_EQ(nvrm_event_wait_kind(ev) != NVRM_EVENT_WAIT_NONE, 1);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	/* the event is gone: nothing below may read it */
	errno = 0;
	CHECK_EQ(nvrm_event_poll(ev, 0), -1);
	CHECK_EQ(errno, EINVAL);
	errno = 0;
	CHECK_EQ(nvrm_event_drain(ev), -1);
	CHECK_EQ(errno, EINVAL);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_E_INVAL);
	CHECK_EQ(nvrm_event_fd(ev), -1);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_NONE);
	CHECK_EQ(strcmp(nvrm_event_note(ev), ""), 0);
	CHECK_EQ(nvrm_event_close(ev), NVRM_E_INVAL);
	/* and the same for a NULL event */
	errno = 0;
	CHECK_EQ(nvrm_event_poll(NULL, 0), -1);
	CHECK_EQ(errno, EINVAL);
	errno = 0;
	CHECK_EQ(nvrm_event_drain(NULL), -1);
	CHECK_EQ(errno, EINVAL);
	CHECK_EQ(nvrm_event_trigger(NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_event_fd(NULL), -1);
	CHECK_EQ(nvrm_event_wait_kind(NULL), NVRM_EVENT_WAIT_NONE);
	teardown(cl);
}

/* A slot that was given back is refused by every call, without anybody
 * reading it: the slot is a place in the pool's own table. */
static void
test_slot_after_free(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot, *again, *other;
	nvrm_sem_wait_req req;
	nvrm_client *cl;
	uint64_t value = 0, va = 0;
	unsigned which;
	int fd = -1;
	nvrm_sem_ext ext;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &other), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_free(pool, slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 1), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 0, 0), NVRM_E_INVAL);
	req.slot = slot;
	req.value = 0;
	CHECK_EQ(nvrm_sem_wait_any(pool, &req, 1, &which, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_free(pool, slot), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "not in use") != NULL);
	/* a pointer that is none of the pool's slots */
	CHECK_EQ(nvrm_sem_pool_read(pool, (nvrm_sem_slot *)(uintptr_t)8,
	    &value), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_read(pool, (nvrm_sem_slot *)((char *)other + 1),
	    &value), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_read(pool, (nvrm_sem_slot *)((char *)other +
	    TEST_PAGE_BYTES), &value), NVRM_E_INVAL);
	/* the other slot lives on, and the freed place is handed out again */
	CHECK_EQ(nvrm_sem_signal(pool, other, 5), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(pool, other, &value), NVRM_OK);
	CHECK_EQ(value, 5);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &again), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_read(pool, again, &value), NVRM_OK);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* Several threads of one client make and destroy pools and open and close
 * events: the client's lists are used under the client's lock. */
#define LIST_THREADS	4
#define LIST_ROUNDS	200

static void *
list_thread(void *arg)
{
	nvrm_client *cl = arg;
	nvrm_sem_pool_params p = { .slots = 2 };
	nvrm_sem_pool *pool;
	nvrm_event *ev;
	int i;

	for (i = 0; i < LIST_ROUNDS; i++) {
		if (nvrm_sem_pool_create(cl, &p, &pool) == NVRM_OK)
			nvrm_sem_pool_destroy(pool);
		if (nvrm_event_open(cl, &ev) == NVRM_OK)
			(void)nvrm_event_close(ev);
	}
	return (NULL);
}

static void
test_client_lists_threads(void)
{
	pthread_t t[LIST_THREADS];
	nvrm_client *cl;
	int i;

	setup();
	cl = open_client();
	for (i = 0; i < LIST_THREADS; i++)
		CHECK_EQ(pthread_create(&t[i], NULL, list_thread, cl), 0);
	for (i = 0; i < LIST_THREADS; i++)
		CHECK_EQ(pthread_join(t[i], NULL), 0);
	CHECK(cl->pools == NULL);
	CHECK(cl->events == NULL);
	teardown(cl);
}

#define LIST(X, N)						\
	X("pool", test_pool_arguments)			\
	X("pool", test_pool_equal_fields)		\
	X("pool", test_event_lost)			\
	X("pool", test_pool_slots)			\
	X("pool", test_pool_values)			\
	X("pool", test_pool_client_close)		\
	X("wait", test_wait_already_there)		\
	X("wait", test_wait_timeout)			\
	X("wait", test_wait_woken)			\
	X("wait", test_wait_stale_wake)			\
	X("wait", test_wait_device_lost)		\
	X("wait", test_wait_client_lost_nomem)	\
	X("wait", test_wait_any)			\
	X("wait", test_wait_failures)			\
	X("wait", test_wait_without_spin)		\
	X("wait", test_wait_value_in_drain)		\
	X("wait", test_wait_no_limit)			\
	X("wait", test_wait_timeout_message)		\
	X("wait", test_wait_fallback_message)		\
	X("handle", test_dead_handles)			\
	X("handle", test_null_arguments)		\
	X("peerlen", test_import_peer_lengths)		\
	X("evdead", test_event_null_and_dead)		\
	X("slotfree", test_slot_after_free)		\
	X("threads", test_client_lists_threads)		\
	X("fork", test_fork_child_release)		\
	X("signal", test_signal)				\
	X("export", test_export_import)			\
	X("event", test_event_object)			\
	X("event", test_event_no_descriptor)		\
	X("event", test_event_other_client)		\
	X("event", test_event_kevent)			\
	X("event", test_event_fallback)			\
	N("noevent", test_backend_without_event,	\
	  "the registry is shared with the other tests")

T_TABLE(sem_tests, LIST);

int
main(void)
{
	t_run(sem_tests, sizeof(sem_tests) / sizeof(sem_tests[0]));
	return (t_done("sem_test"));
}
