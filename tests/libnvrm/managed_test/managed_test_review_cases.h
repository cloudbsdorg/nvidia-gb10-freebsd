/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_review_cases.h - messages, structure sizes, the queries of a
 * child, a free that drains, and a removal that is retried.  Included by
 * managed_test.c, in order; not a file of its own.
 */

/* The session is gone when a close fails: its refusal is told in err, and an
 * address whose unmap was refused is never offered again. */
static void
test_close_message(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info ri;
	nvrm_va_params vp;
	uint64_t va = 0;
	char err[200];

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	ri = alloc_range(m, 4096, 0, NULL);
	nvrm_fake_uvm_fail(OP(RANGE_UNMAP), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_E_IO);
	CHECK(strstr(err, "unmap the UVM range") != NULL);
	{
		char two[2] = { 'x', 'y' };

		/* no room for a message: none is written */
		m = session(clients[0]);
		CHECK_EQ(nvrm_managed_close(m, two, 0), NVRM_OK);
		CHECK(two[0] == 'x' && two[1] == 'y');
	}
	/* the range may still be mapped: its address stays reserved */
	vp = (nvrm_va_params){ .bytes = 4096, .fixed = ri.addr };
	CHECK(nvrm_va_reserve(clients[0], &vp, &va) != NVRM_OK);
	(void)munmap((void *)(uintptr_t)ri.addr, (size_t)ri.length);
	/* two refusals: the first one is the answer, and err tells it */
	m = session(clients[0]);
	{
		nvrm_chan *c2 = make_chan(clients[0]);

		CHECK_EQ(add_gpu(m, clients[0], c2), NVRM_OK);
		ri = alloc_range(m, 4096, 0, NULL);
		nvrm_fake_uvm_fail(OP(RANGE_UNMAP), 1,
		    NVRM_FAKE_UVM_FAIL_SYSCALL);
		nvrm_fake_uvm_fail(OP(CHAN_UNREGISTER), 1,
		    NVRM_FAKE_UVM_FAIL_STATUS);
		CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_E_IO);
		CHECK(strstr(err, "unmap the UVM range") != NULL);
		CHECK(strstr(err, "UNREGISTER_CHANNEL") == NULL);
		(void)munmap((void *)(uintptr_t)ri.addr, (size_t)ri.length);
		nvrm_chan_destroy(c2);
	}
	/* a close that does not drain says so in err too */
	m = session(clients[0]);
	{
		nvrm_chan *ch = make_chan(clients[0]);

		CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
		ch->submitted++;
		CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_E_BUSY);
		CHECK(strstr(err, "did not drain") != NULL);
		ch->submitted--;
		CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	}
	teardown();
}

static void *
other_query(void *arg)
{
	nvrm_managed_info info = { 0 };

	return (nvrm_managed_info_get(arg, &info) == NVRM_OK ? NULL : arg);
}

/* Pause a public query immediately before it takes the session lock. */
static pthread_barrier_t at_lock;
static _Thread_local pthread_mutex_t *pause_lock;
int __real_pthread_mutex_lock(pthread_mutex_t *);

int
__wrap_pthread_mutex_lock(pthread_mutex_t *lock)
{
	if (lock == pause_lock) {
		pause_lock = NULL;
		(void)pthread_barrier_wait(&at_lock);
		(void)pthread_barrier_wait(&at_lock);
	}
	return (__real_pthread_mutex_lock(lock));
}

static void *
paused_query(void *arg)
{
	nvrm_managed *m = arg;
	nvrm_managed_info info = { 0 };

	pause_lock = &m->lock;
	return (nvrm_managed_info_get(m, &info) == NVRM_E_INVAL ? NULL : arg);
}

static void
test_close_query(void)
{
	pthread_t thread;
	void *answer;
	nvrm_managed *m;

	setup(1);
	m = session(clients[0]);
	/* Keep the old implementation alive so the failure is deterministic. */
	CHECK(nvrm_managed_acquire(m));
	CHECK_EQ(pthread_barrier_init(&at_lock, NULL, 2), 0);
	CHECK_EQ(pthread_create(&thread, NULL, paused_query, m), 0);
	(void)pthread_barrier_wait(&at_lock);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	CHECK_EQ(m->refs, 2);
	(void)pthread_barrier_wait(&at_lock);
	CHECK_EQ(pthread_join(thread, &answer), 0);
	CHECK(answer == NULL);
	CHECK_EQ(pthread_barrier_destroy(&at_lock), 0);
	nvrm_managed_unref(m);
	teardown();
}

/* Each session has its own message, and a successful call clears it. */
static void
test_messages(void)
{
	nvrm_managed *a, *b;
	nvrm_managed_info info = { 0 };
	const char *ma, *mb;
	int rc;

	setup(2);
	a = session(clients[0]);
	b = session(clients[1]);
	alloc_range(a, 0, 0, &rc);
	CHECK_EQ(rc, NVRM_E_INVAL);
	alloc_range(b, 4096, 0, &rc);
	CHECK_EQ(rc, NVRM_E_INVAL);
	pthread_t thread;
	void *answer;

	CHECK_EQ(pthread_create(&thread, NULL, other_query, a), 0);
	CHECK_EQ(pthread_join(thread, &answer), 0);
	CHECK(answer == NULL);
	ma = nvrm_managed_errmsg(a);
	mb = nvrm_managed_errmsg(b);
	CHECK(ma != mb);
	CHECK(strstr(ma, "needs a length") != NULL);
	CHECK(strstr(mb, "add a GPU") != NULL);
	CHECK_EQ(nvrm_managed_info_get(a, &info), NVRM_OK);
	CHECK_STR(nvrm_managed_errmsg(a), "");
	/* a missing argument says so */
	CHECK_EQ(nvrm_managed_alloc(a, NULL, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(a), "parameters") != NULL);
	CHECK_EQ(nvrm_managed_gpu_add(a, clients[0], NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(a), "parameters") != NULL);
	CHECK_EQ(nvrm_managed_chan_register(a, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_chan_unregister(a, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(a), "channel") != NULL);
	CHECK_EQ(nvrm_managed_close(a, NULL, 0), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(b, NULL, 0), NVRM_OK);
	teardown();
}

/* The structures a caller passes are checked, and a child asks nothing. */
static void
test_sizes_and_children(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info ri, bad = { .size = 8 };
	nvrm_managed_alloc_params ap = { .bytes = 4096 };
	nvrm_managed_info info = { 0 };

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	CHECK_EQ(nvrm_managed_alloc(m, &ap, &bad), NVRM_E_INVAL);
	ri = alloc_range(m, 4096, 0, NULL);
	CHECK_EQ(nvrm_managed_range_get(m, ri.addr, &bad), NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(m), "right size") != NULL);
	CHECK_EQ(nvrm_managed_range_get(m, ri.addr, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_info_get(m, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(m), "right size") != NULL);
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_managed_range_get(m, ri.addr, &ri), NVRM_E_DENIED);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_E_DENIED);
	nvrm_getpid_hook = NULL;
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

/* A free waits for the GPU's work: it never unmaps what a queue may use. */
static void
test_free_drains(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_managed_range_info ri, got = { 0 };

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	ri = alloc_range(m, 4096, 0, NULL);
	ch->submitted++;
	nvrm_fake_uvm_log_clear();
	CHECK_EQ(nvrm_managed_free(m, ri.addr), NVRM_E_BUSY);
	EXPECT_LOG();
	CHECK_EQ(nvrm_managed_range_get(m, ri.addr, &got), NVRM_OK);
	ch->submitted--;
	CHECK_EQ(nvrm_managed_free(m, ri.addr), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

/* A GPU that the module refuses to let go stays in the session as far along
 * as it got, and a retry finishes; only its own channels hold it back. */
static void
test_remove_retry(void)
{
	nvrm_managed *m;
	nvrm_chan *a, *b;
	nvrm_managed_info info = { 0 };
	int ops[3] = { OP(CHAN_UNREGISTER), OP(VASPACE_UNREGISTER),
	    OP(GPU_UNREGISTER) };
	unsigned i;

	setup(2);
	m = session(clients[0]);
	a = make_chan(clients[0]);
	b = make_chan(clients[1]);
	CHECK_EQ(add_gpu(m, clients[0], a), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[1], b), NVRM_OK);
	for (i = 0; i < 3; i++) {
		nvrm_fake_uvm_fail(ops[i], 1, NVRM_FAKE_UVM_FAIL_STATUS);
		CHECK_EQ(nvrm_managed_gpu_remove(m, clients[1]), NVRM_E_RM);
		CHECK(clients[1]->managed == m);
		CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
		CHECK_EQ(info.gpus, 2);
		CHECK_EQ(nvrm_managed_gpu_remove(m, clients[1]), NVRM_OK);
		CHECK(clients[1]->managed == NULL);
		/* it joins again, with its channel */
		CHECK_EQ(add_gpu(m, clients[1], b), NVRM_OK);
	}
	/* the work of the newest GPU stops a close at the first GPU */
	b->submitted++;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_E_BUSY);
	b->submitted--;
	/* the other GPU's work does not hold this one back */
	a->submitted++;
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[1]), NVRM_OK);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_E_BUSY);
	a->submitted--;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

/* A release that finds nothing where the pointer said: a client or a channel
 * whose session has no record of it (a removal got there first). */
static void
test_release_races(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_managed_info info = { 0 };

	setup(2);
	m = session(clients[0]);
	ch = make_chan(clients[1]);
	/* the pointers name the session; its lists do not have them */
	clients[1]->managed = m;
	ch->managed = m;
	nvrm_chan_destroy(ch);
	nvrm_client_close(clients[1]);
	clients[1] = NULL;
	nclients = 1;
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

/* A dead channel is not work in flight: the GPU joins, and a close does not
 * wait for it. */
static void
test_dead_channel(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	ch->submitted++;
	ch->state = NVRM_CHAN_DEAD;
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	ch->state = NVRM_CHAN_ALIVE;
	ch->submitted--;
	teardown();
}

/* The hooks hold the session by a reference: a session that closes while a
 * hook holds it is freed by the hook's last release, and a pointer to a
 * session that is gone hands out nothing. */
static void
test_references(void)
{
	nvrm_managed *m, *gone;
	nvrm_chan *ch;
	int dummy;

	setup(2);
	m = session(clients[0]);
	nvrm_fake_uvm_fail(OP(VASPACE_REGISTER), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	nvrm_fake_uvm_fail(OP(GPU_UNREGISTER), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_E_RM);
	CHECK_EQ(m->ngpus, 1);
	ch = make_chan(clients[0]);
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_E_INVAL);
	int rc;
	alloc_range(m, 4096, 0, &rc);
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	ch->submitted++;
	nvrm_chan_destroy(ch);
	CHECK_EQ(m->nchans, 1);
	if (m->nchans != 0) {
		ch->submitted--;
		nvrm_fake_uvm_fail(OP(CHAN_UNREGISTER), 1, NVRM_FAKE_UVM_FAIL_STATUS);
		nvrm_chan_destroy(ch);
		CHECK_EQ(m->nchans, 1);
		if (m->nchans != 0)
			nvrm_chan_destroy(ch);
		CHECK_EQ(m->nchans, 0);
	}
	CHECK(nvrm_managed_acquire(m));
	CHECK(nvrm_managed_acquire(m));
	nvrm_managed_unref(m);			/* one still holds it */
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	/* closed, held: the memory stays, nothing new is handed out */
	CHECK(!nvrm_managed_acquire(m));
	CHECK_EQ(m->closed, 1);
	nvrm_managed_unref(m);			/* the last one frees it */
	/* a pointer that names no live session */
	gone = (nvrm_managed *)&dummy;
	ch = make_chan(clients[1]);
	clients[1]->managed = gone;
	ch->managed = gone;
	nvrm_chan_destroy(ch);
	nvrm_client_close(clients[1]);
	clients[1] = NULL;
	teardown();
}
