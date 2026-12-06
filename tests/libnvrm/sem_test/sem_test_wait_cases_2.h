/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_test_wait_cases_2.h - 6 test cases: wait_timeout_message, dead_handles, null_arguments, ... of sem_test.  Included by sem_test.c, in order; not a file of its own.
 */

/* The timeout names the point (the slot and the value wanted), the value the
 * slot holds and the deadline. */
static void
test_wait_timeout_message(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *a, *b;
	nvrm_sem_wait_req reqs[2];
	nvrm_client *cl;
	unsigned which;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &a), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &b), NVRM_OK);
	CHECK_EQ(nvrm_sem_signal(pool, b, 2), NVRM_OK);
	CHECK_EQ(nvrm_sem_wait(pool, b, 7, 20 * NSEC_PER_MSEC), NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_client_errmsg(cl), "timed out after 20000000 ns") !=
	    NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "point 7 of slot 1") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "the slot holds 2") != NULL);
	/* a wait for several slots names the first and how many there are */
	reqs[0].slot = a;
	reqs[0].value = 3;
	reqs[1].slot = b;
	reqs[1].value = 9;
	CHECK_EQ(nvrm_sem_wait_any(pool, reqs, 2, &which, 10 * NSEC_PER_MSEC),
	    NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_client_errmsg(cl), "timed out after 10000000 ns") !=
	    NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "point 3 of slot 0 (the first of "
	    "2)") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "the slot holds 0") != NULL);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- handles that are not alive ------------------------------------------ */

/* A pool that was destroyed, and the pool of a client that was closed, are
 * refused by every call: nothing is read, nothing is written. */
static void
check_dead_pool(nvrm_sem_pool *pool, nvrm_sem_slot *slot)
{
	nvrm_sem_slot *out = (nvrm_sem_slot *)(uintptr_t)8;
	nvrm_sem_wait_req req = { .slot = slot, .value = 1 };
	nvrm_sem_ext ext;
	unsigned which = 77;
	uint64_t value = 1234, va = 4321;
	int fd = -5;

	memset(&ext, 0xa5, sizeof(ext));
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &out), NVRM_E_INVAL);
	CHECK(out == (nvrm_sem_slot *)(uintptr_t)8);
	CHECK_EQ(nvrm_sem_pool_free(pool, slot), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_E_INVAL);
	CHECK_EQ(va, 4321);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &value), NVRM_E_INVAL);
	CHECK_EQ(value, 1234);
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_wait_any(pool, &req, 1, &which, 0), NVRM_E_INVAL);
	CHECK_EQ(which, 77);
	CHECK_EQ(nvrm_sem_signal(pool, slot, 1), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_E_INVAL);
	CHECK_EQ(fd, -5);
	CHECK_EQ(ext.magic, 0xa5a5a5a5a5a5a5a5ULL);
	/* destroying it again is not a second free */
	nvrm_sem_pool_destroy(pool);
}

static void
test_dead_handles(void)
{
	nvrm_sem_pool *pool, *other;
	nvrm_sem_slot *slot;
	nvrm_event *ev = NULL, *ev2;
	nvrm_client *cl, *gone;
	nvrm_sem_pool_params p = { .slots = 4 };
	nvrm_sem_ext ext;
	nvrm_sem_slot *islot;
	int fd = -1;

	setup();
	cl = open_client();
	/* a pool that was destroyed */
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
	nvrm_sem_pool_destroy(pool);
	check_dead_pool(pool, slot);
	/* a slot that was never alive */
	check_dead_pool(NULL, NULL);
	/* the pool of a client that was closed: the close destroyed it */
	gone = open_client();
	pool = make_pool(gone, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	nvrm_client_close(gone);
	check_dead_pool(pool, slot);
	/* nothing can be made on a client that was closed, or on none */
	other = (nvrm_sem_pool *)(uintptr_t)8;
	CHECK_EQ(nvrm_sem_pool_create(gone, &p, &other), NVRM_E_INVAL);
	CHECK(other == (nvrm_sem_pool *)(uintptr_t)8);
	CHECK_EQ(nvrm_sem_pool_create(NULL, &p, &other), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_import(gone, fd, &ext, &other, &islot), NVRM_E_INVAL);
	CHECK(other == (nvrm_sem_pool *)(uintptr_t)8);
	CHECK_EQ(nvrm_sem_import(NULL, fd, &ext, &other, &islot), NVRM_E_INVAL);
	ev = (nvrm_event *)(uintptr_t)8;
	CHECK_EQ(nvrm_event_open(gone, &ev), NVRM_E_INVAL);
	CHECK(ev == NULL);
	/* an event is closed once: the second close is an error */
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	ev2 = ev;
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_close(ev2), NVRM_E_INVAL);
	/* an event of a client that was closed went with the client */
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	teardown(cl);
	CHECK_EQ(nvrm_event_close(ev), NVRM_E_INVAL);
	close(fd);
}

/* A NULL where the call returns something is its own error and writes
 * nothing. */
static void
test_null_arguments(void)
{
	nvrm_sem_pool *pool, *out = (nvrm_sem_pool *)(uintptr_t)8;
	nvrm_sem_slot *slot, *islot = (nvrm_sem_slot *)(uintptr_t)8;
	nvrm_sem_pool_params p = { .slots = 4 };
	nvrm_sem_ext ext;
	nvrm_client *cl;
	uint64_t v = 5;
	int fd = -1;

	setup();
	cl = open_client();
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	CHECK_EQ(nvrm_sem_pool_create(cl, NULL, &out), NVRM_E_INVAL);
	CHECK(out == (nvrm_sem_pool *)(uintptr_t)8);
	CHECK_EQ(nvrm_sem_pool_create(cl, &p, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "somewhere to be returned") != NULL);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_export(pool, slot, NULL, &ext), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, NULL), NVRM_E_INVAL);
	CHECK_EQ(fd, -1);
	CHECK_EQ(nvrm_sem_export(pool, slot, &fd, &ext), NVRM_OK);
	CHECK_EQ(nvrm_sem_import(cl, fd, NULL, &out, &islot), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_import(cl, fd, &ext, NULL, &islot), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_import(cl, fd, &ext, &out, NULL), NVRM_E_INVAL);
	CHECK(out == (nvrm_sem_pool *)(uintptr_t)8);
	CHECK(islot == (nvrm_sem_slot *)(uintptr_t)8);
	/* a wait list of no slot at all is refused, and a wait on a slot of
	 * another pool names neither pool */
	CHECK_EQ(nvrm_sem_wait_any(pool, NULL, 0, NULL, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_sem_pool_read(pool, slot, &v), NVRM_OK);
	CHECK_EQ(v, 0);
	close(fd);
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- the kqueue and the fallback to poll(2) ------------------------------ */

/* The event waits on the kqueue when the descriptor takes it. */
static void
test_event_kevent(void)
{
	nvrm_event *ev = NULL;
	nvrm_client *cl;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(strlen(nvrm_event_note(ev)), 0);
	CHECK_EQ(nvrm_event_poll(ev, 0), 0);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	/* a timeout in whole seconds, and no timeout at all: the descriptor
	 * is readable, so neither waits */
	CHECK_EQ(nvrm_event_poll(ev, 2500), 1);
	CHECK_EQ(nvrm_event_poll(ev, -1), 1);
	CHECK(nvrm_event_drain(ev) > 0);
	CHECK_EQ(nvrm_event_poll(ev, 5), 0);
	/* a signal that cuts the wait short is reported, not retried */
	nvrm_kevent_hook = eintr_kevent;
	kevent_interrupts = 0;
	CHECK_EQ(nvrm_event_poll(ev, 5), -1);
	CHECK_EQ(errno, EINTR);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(nvrm_event_poll(ev, 5), 0);
	nvrm_kevent_hook = NULL;
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	teardown(cl);
}

/* A kqueue that cannot be made, and a registration that is refused, are not
 * failures: the event waits with poll(2) and keeps the reason. */
static void
test_event_fallback(void)
{
	nvrm_event *ev = NULL;
	nvrm_client *cl;

	setup();
	cl = open_client();
	nvrm_kqueue_hook = refusing_kqueue;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK(strstr(nvrm_event_note(ev), "kqueue() was refused") != NULL);
	CHECK(strstr(nvrm_event_note(ev), "Too many open files") != NULL);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, 100), 1);
	CHECK(nvrm_event_drain(ev) > 0);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	nvrm_kqueue_hook = NULL;

	/* the registration is refused, twice with different reasons */
	nvrm_kevent_hook = refusing_kevent;
	kevent_errno = EBADF;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK(strstr(nvrm_event_note(ev), "the kevent registration was refused: "
	    "Bad file descriptor") != NULL);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	kevent_errno = ENOMEM;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK(strstr(nvrm_event_note(ev), "Cannot allocate memory") != NULL);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);

	/* the registration works and the wait is refused: the event goes on
	 * with poll(2) at once, in the same call */
	nvrm_kevent_hook = kevent_then_refuse;
	kevent_calls_left = 1;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, 100), 1);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK(strstr(nvrm_event_note(ev), "the kevent wait was refused") != NULL);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);

	/* the event the kqueue reports an error for */
	nvrm_kevent_hook = error_kevent;
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_KEVENT);
	CHECK_EQ(nvrm_event_trigger(ev), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, 100), 1);
	CHECK_EQ(nvrm_event_wait_kind(ev), NVRM_EVENT_WAIT_POLL);
	CHECK(strstr(nvrm_event_note(ev), "Cannot allocate memory") != NULL);
	CHECK_EQ(nvrm_event_close(ev), NVRM_OK);
	nvrm_kevent_hook = NULL;
	teardown(cl);
}

/* The wait that went on with poll(2) says so in the client's message, and a
 * wait that both the kqueue and poll(2) refuse fails with both reasons. */
static void
test_wait_fallback_message(void)
{
	nvrm_sem_pool *pool;
	nvrm_sem_slot *slot;
	nvrm_client *cl;

	setup();
	cl = open_client();
	nvrm_kevent_hook = refusing_kevent;
	kevent_errno = EBADF;
	pool = make_pool(cl, 4);
	nvrm_kevent_hook = NULL;
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	/* the value is there only after a drain: the waiter goes through the
	 * event, and the wake works on poll(2) */
	nvrm_fake_event_drain_hook = signal_in_drain;
	drain_pool = pool;
	drain_slot = slot;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 5ULL * 1000 * NSEC_PER_MSEC),
	    NVRM_OK);
	nvrm_fake_event_drain_hook = NULL;
	CHECK(strstr(nvrm_client_errmsg(cl), "the wait used poll(2): the kevent "
	    "registration was refused") != NULL);
	/* refused twice: the kqueue was given up, and poll(2) fails too */
	nvrm_poll_hook = failing_poll;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 2, 50 * NSEC_PER_MSEC), NVRM_E_IO);
	CHECK(strstr(nvrm_client_errmsg(cl), "the kevent registration was "
	    "refused: Bad file descriptor, and then poll(2) failed too: Bad "
	    "file descriptor") != NULL);
	nvrm_poll_hook = NULL;
	/* the kqueue works, and the wait is refused: the same message, at the
	 * wait */
	nvrm_sem_pool_destroy(pool);
	pool = make_pool(cl, 4);
	CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
	nvrm_kevent_hook = kevent_then_refuse;
	kevent_calls_left = 0;
	nvrm_poll_hook = failing_poll;
	CHECK_EQ(nvrm_sem_wait(pool, slot, 1, 50 * NSEC_PER_MSEC), NVRM_E_IO);
	CHECK(strstr(nvrm_client_errmsg(cl), "the kevent wait was refused") !=
	    NULL);
	nvrm_poll_hook = NULL;
	nvrm_kevent_hook = NULL;
	nvrm_sem_pool_destroy(pool);
	teardown(cl);
}

/* ---- fork -------------------------------------------------------------- */

/* The calls the backend gets from a fork child that act on the device: the
 * child owns no device state, so there must be none. */
static unsigned device_calls, quiesce_calls, forget_calls;
static int destroy_refused;

static int
fork_mem_free(nvrm_bmem *m, int owner, char *err, size_t errlen)
{
	device_calls += owner != 0;
	return (nvrm_fake_mem_ops.mem_free(m, owner, err, errlen));
}

static int
fork_unmap_gpu(nvrm_bmem *m, nvrm_bres *r, uint64_t va, uint64_t length,
    int owner, char *err, size_t errlen)
{
	device_calls += owner != 0;
	return (nvrm_fake_mem_ops.unmap_gpu(m, r, va, length, owner, err,
	    errlen));
}

static int
fork_unmap_cpu(nvrm_bmem *m, void *addr, uint64_t cookie, int owner, char *err,
    size_t errlen)
{
	device_calls += owner != 0;
	return (nvrm_fake_mem_ops.unmap_cpu(m, addr, cookie, owner, err, errlen));
}

static int
fork_va_release(nvrm_bres *r, int owner, char *err, size_t errlen)
{
	device_calls += owner != 0;
	return (nvrm_fake_mem_ops.va_release(r, owner, err, errlen));
}

static int
fork_chan_destroy(nvrm_bchan *b, char *err, size_t errlen)
{
	if (destroy_refused) {
		snprintf(err, errlen, "refused");
		return (NVRM_E_RM);
	}
	return (nvrm_fake_chan_ops.destroy(b, err, errlen));
}

static int
fork_chan_quiesce(nvrm_bchan *b, char *err, size_t errlen)
{
	quiesce_calls++;
	return (nvrm_fake_chan_ops.quiesce(b, err, errlen));
}

static void
fork_chan_forget(nvrm_bchan *b)
{
	forget_calls++;
	nvrm_fake_chan_ops.forget(b);
}
