/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_test_wait_cases.h - 8 test cases: wait_no_limit, signal, export_import, ... of sem_test.  Included by sem_test.c, in order; not a file of its own.
 */

static void *
signaller(void *arg)
{
	(void)arg;
	usleep(30000);
	/* The result is checked by the main thread: the check counter of the
	 * harness belongs to one thread. */
	signaller_rc = nvrm_sem_signal(limit_pool, limit_slot, 1);
	return (NULL);
}

static void
test_wait_no_limit(void)
{
	pthread_t tid;
	nvrm_client *cl;
	uint64_t start, elapsed;

	setup();
	cl = open_client();
	limit_pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(limit_pool, &limit_slot), NVRM_OK);
	signaller_rc = -1;
	CHECK_EQ(pthread_create(&tid, NULL, signaller, NULL), 0);
	start = now_ms();
	CHECK_EQ(nvrm_sem_wait(limit_pool, limit_slot, 1, UINT64_MAX), NVRM_OK);
	elapsed = now_ms() - start;
	CHECK(elapsed < 1000);
	CHECK(pthread_join(tid, NULL) == 0);
	CHECK_EQ(signaller_rc, NVRM_OK);
	nvrm_sem_pool_destroy(limit_pool);
	teardown(cl);
}

/* ---- the signal -------------------------------------------------------- */

static void
test_signal(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	/* a slot of another pool is refused */
	CHECK_EQ(nvrm_sem_signal(pool, NULL, 1), NVRM_E_INVAL);
	/* the backend cannot raise the wake */
	nvrm_fake_event_fail(0x2);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 1), NVRM_E_IO);
	nvrm_fake_event_fail(0);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- the external semaphore descriptor --------------------------------- */

static void
test_export_import(void)
{
	nvrm_sem_pool *pool, *imported;
	nvrm_sem_slot *slot, *islot;
	nvrm_sem_ext ext, bad;
	nvrm_client *cl, *cl2;
	unsigned n;
	int fd = -1, rc;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 9), NVRM_OK);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
	CHECK(fd >= 0);
	CHECK_EQ(ext.magic, NVRM_SEM_EXT_MAGIC);
	CHECK_EQ(ext.version, NVRM_SEM_EXT_VERSION);
	CHECK_EQ(ext.slot_bytes, NVRM_SEM_SLOT_BYTES);
	CHECK_EQ(ext.reserved, 0);
	CHECK_EQ(ext.pool_bytes, 4 * NVRM_SEM_SLOT_BYTES);
	CHECK(ext.slot < 4);

	/* a peer imports the pool and the slot */
	cl2 = open_client();
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot), NVRM_OK);
	CHECK(imported != NULL);
	CHECK(islot != NULL);
	{
		uint64_t value = 0;

		CHECK_EQ(nvrm_sem_pool_read(imported, islot, &value), NVRM_OK);
		CHECK_EQ(value, 9);
	}
	/* an imported pool has no GPU mapping and cannot be exported again */
	{
		uint64_t va = 0;

		CHECK_EQ(nvrm_sem_pool_slot_va(imported, islot, &va),
		    NVRM_E_NOTSUP);
	}
	CHECK_EQ(nvrm_sem_export(imported, islot, &fd, &bad), NVRM_E_NOTSUP);

	/* a descriptor that is not ours is refused */
	bad = ext;
	bad.magic = 1;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.version = 99;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.slot_bytes = 4;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.reserved = 1;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.pool_bytes = 0;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.pool_bytes = 3;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);
	bad = ext;
	bad.slot = 99;
	CHECK_EQ(nvrm_sem_import(cl2, fd, &bad, &imported, &islot), NVRM_E_INVAL);

	/* the allocations of the import */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot), NVRM_E_NOMEM);
	fail_calloc_at(2);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot), NVRM_E_NOMEM);
	fail_calloc_at(3);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot), NVRM_E_NOMEM);
	fail_calloc_at(0);

	/* every allocation of the import, one at a time */
	for (n = 1; n < 20; n++) {
		fail_calloc_at(n);
		rc = nvrm_sem_import(cl2, fd, &ext, &imported, &islot);
		fail_calloc_at(0);
		if (rc == NVRM_OK) {
			nvrm_sem_pool_destroy(imported);
			imported = NULL;
			break;
		}
		CHECK_EQ(rc, NVRM_E_NOMEM);
		CHECK(imported == NULL);
	}
	CHECK(n > 3 && n < 20);

	/* the CPU mapping of the imported memory cannot be made */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_MAP_CPU, 1);
	CHECK(nvrm_sem_import(cl2, fd, &ext, &imported, &islot) != NVRM_OK);
	nvrm_fake_mem_fail_clear();

	/* the event of the importing client cannot be opened */
	nvrm_fake_event_fail(0x1);
	CHECK(nvrm_sem_import(cl2, fd, &ext, &imported, &islot) != NVRM_OK);
	nvrm_fake_event_fail(0);

	/* a descriptor that is not one */
	close(fd);
	CHECK_EQ(nvrm_sem_import(cl2, fd, &ext, &imported, &islot) != NVRM_OK, 1);
	nvrm_client_close(cl2);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- the event --------------------------------------------------------- */

static void
test_event_object(void)
{
	nvrm_event *ev = NULL;
	nvrm_client *cl;
	int fd;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK(ev != NULL);
	fd = nvrm_event_fd(ev);
	CHECK(fd >= 0);
	CHECK(fcntl(fd, F_GETFD) != -1);
	/* nothing has happened: the poll waits and times out */
	CHECK_EQ(nvrm_event_poll(ev, 0), 0);
	/* the trigger makes the descriptor readable */
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, 100), 1);
	CHECK(nvrm_event_drain(ev) > 0);
	CHECK_EQ(nvrm_event_drain(ev), 0);
	/* the pipe takes the kqueue: the event waits with it */
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_close(NULL), NVRM_OK);
	/* a descriptor that cannot be read: the drain and the poll(2) wait
	 * fail (a kqueue forgets a descriptor that is closed, so this event
	 * waits with poll(2)) */
	nvrm_kqueue_hook = refusing_kqueue;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	nvrm_kqueue_hook = NULL;
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK_EQ(nvrm_event_poll(ev, 0), 0);
	fd = nvrm_event_fd(ev);
	close(fd);
	CHECK_EQ(nvrm_event_drain(ev), -1);
	CHECK_EQ(nvrm_event_poll(ev, 0), -1);
	CHECK_EQ(errno, EBADF);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);

	/* the backend refuses to open the event */
	nvrm_fake_event_fail(0x1);
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_OPEN);
	CHECK(ev == NULL);
	nvrm_fake_event_fail(0);

	/* the allocation of the event */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* the allocation of the backend's own event */
	fail_calloc_at(2);
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* an event still open when the client closes is closed with it */
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	teardown(cl);
}

/* The pipe of the fake event cannot be made: the descriptor limit of the
 * process is reached. */
static void
test_event_no_descriptor(void)
{
	struct rlimit rl, save;
	nvrm_event *ev = NULL;
	nvrm_client *cl;

	setup();
	cl = open_client();
	if (getrlimit(RLIMIT_NOFILE, &save) == 0) {
		rl = save;
		rl.rlim_cur = 3;	/* only the standard descriptors are left */
		if (setrlimit(RLIMIT_NOFILE, &rl) == 0) {
			CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_OPEN);
			CHECK(ev == NULL);
			(void)setrlimit(RLIMIT_NOFILE, &save);
		}
	}
	nvrm_client_close(cl);
	teardown(NULL);
}

/* The raise of one client leaves the descriptor of another one alone. */
static void
test_event_other_client(void)
{
	nvrm_event *ev1 = NULL, *ev2 = NULL;
	nvrm_client *cl1, *cl2;

	setup();
	cl1 = open_client();
	cl2 = open_client();
	CHECK_EQ(nvrm_event_open(cl1, &ev1), NVRM_OK);
	CHECK_EQ(nvrm_event_open(cl2, &ev2), NVRM_OK);
	nvrm_fake_event_raise(cl1->bc);
	CHECK_EQ(nvrm_event_poll(ev1, 0), 1);
	CHECK_EQ(nvrm_event_poll(ev2, 0), 0);
	CHECK(nvrm_event_drain(ev1) > 0);
	nvrm_event_close(ev1);
	nvrm_event_close(ev2);
	nvrm_client_close(cl2);
	teardown(cl1);
}

/* The wait that meets a signal that interrupts it, and the wait that
 * cannot poll at all. */
static void
test_wait_failures(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	/* The poll hook stands in for poll(2): the kqueue is refused, so the
	 * event of the pool waits with poll(2). */
	nvrm_kqueue_hook = refusing_kqueue;
	pool = make_pool(cl, 4);
	nvrm_kqueue_hook = NULL;
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	/* a signal interrupts the wait: the wait goes on */
	poll_calls = 0;
	nvrm_poll_hook = eintr_poll;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	nvrm_poll_hook = NULL;
	/* the poll cannot work at all */
	nvrm_poll_hook = failing_poll;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC), NVRM_E_IO);
	nvrm_poll_hook = NULL;
	/* the event cannot be drained */
	nvrm_fake_event_fail(0x4);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC), NVRM_E_IO);
	nvrm_fake_event_fail(0);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* A backend without an OS event: the pool is there, the wait is not. */
static void
test_backend_without_event(void)
{
	nvrm_backend_ops be = nvrm_backend_fake_ops;
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_event *ev = NULL;
	nvrm_client *cl;
	uint64_t value;

	setup();
	be.name = "fake-noevent";
	be.event = NULL;
	nvrm_registry_reset();
	CHECK_EQ(nvrm_backend_register(&be), NVRM_OK);
	{
		nvrm_enum_opts o = { .backend = "fake-noevent" };
		char err[200];

		CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	}
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_E_NOTSUP);
	CHECK(ev == NULL);
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC),
	    NVRM_E_NOTSUP);
	CHECK(strstr(nvrm_client_errmsg(cl), "no OS event") != NULL);
	/* the signal stores the value and says the wake did not happen */
	CHECK_EQ(nvrm_sem_signal(pool, slot, 3), NVRM_E_NOTSUP);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_OK);
	CHECK_EQ(value, 3);
	/* an imported pool of that backend has no event either */
	{
		nvrm_sem_pool *ip = NULL;
		nvrm_sem_slot *islot = NULL;
		nvrm_sem_ext ext;
		int fd = -1;

		CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
		CHECK_EQ(nvrm_sem_import(cl, fd, &ext, &ip, &islot), NVRM_OK);
		CHECK_EQ(nvrm_sem_wait(ip, islot, 1, 50 * NSEC_PER_MSEC),
		    NVRM_E_NOTSUP);
		nvrm_sem_pool_destroy(ip);
		close(fd);
	}
	nvrm_sem_pool_destroy(pool);
	nvrm_client_close(cl);
	nvrm_registry_reset();
	nvrm_registry_builtin();
	ctx = NULL;
}
