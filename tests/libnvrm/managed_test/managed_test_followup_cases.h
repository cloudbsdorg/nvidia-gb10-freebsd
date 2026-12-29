/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_followup_cases.h - the descriptor closes, the unregistration
 * of a channel that has work, the message after a skipped address, and the
 * initialisation flags.  Included by managed_test.c, in order; not a file of
 * its own.
 */

/* The close(2) of the two descriptors is part of the answer of a close: a
 * failure is the first error when nothing before it failed, the other
 * descriptor is still closed, and the session is gone either way. */
static void
test_close_descriptor_failures(void)
{
	nvrm_managed *m;
	char err[NVRM_MANAGED_ERRLEN];
	int got[LOG_MAX];
	unsigned n;

	setup(1);
	/* the memory-map descriptor: refused, the node's one still closes */
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	nvrm_fake_uvm_log_clear();
	nvrm_fake_uvm_fail(OP(MM_UNBIND), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_E_IO);
	CHECK(strstr(err, "close the UVM memory-map descriptor") != NULL);
	n = get_log(got);
	CHECK(n >= 2 && got[n - 2] == -OP(MM_UNBIND) &&
	    got[n - 1] == OP(NODE_CLOSE));
	expect_clean();
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_E_INVAL);
	/* the node's descriptor */
	m = session(clients[0]);
	nvrm_fake_uvm_log_clear();
	nvrm_fake_uvm_fail(OP(NODE_CLOSE), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_E_IO);
	CHECK(strstr(err, "close the UVM descriptor") != NULL);
	CHECK(strstr(err, "memory-map") == NULL);
	expect_clean();
	/* both refused: the first is the answer; an earlier refusal wins */
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	nvrm_fake_uvm_fail(OP(GPU_UNREGISTER), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	nvrm_fake_uvm_fail(OP(MM_UNBIND), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	nvrm_fake_uvm_fail(OP(NODE_CLOSE), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_E_RM);
	CHECK(strstr(err, "UNREGISTER_GPU") != NULL);
	expect_clean();
	m = session(clients[0]);
	nvrm_fake_uvm_fail(OP(MM_UNBIND), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	nvrm_fake_uvm_fail(OP(NODE_CLOSE), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_E_RM);
	CHECK(strstr(err, "memory-map") != NULL);
	expect_clean();
	/* an open that fails and whose cleanup close fails too tells the step
	 * that failed, not the close */
	{
		nvrm_managed_params p = { 0, 0 };

		m = NULL;
		nvrm_fake_uvm_fail(OP(MM_BIND), 1, NVRM_FAKE_UVM_FAIL_STATUS);
		nvrm_fake_uvm_fail(OP(NODE_CLOSE), 1,
		    NVRM_FAKE_UVM_FAIL_SYSCALL);
		CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err,
		    sizeof(err)), NVRM_E_RM);
		CHECK(strstr(err, "UVM_MM_INITIALIZE") != NULL);
		CHECK(strstr(err, "system call") == NULL);
		expect_clean();
	}
	/* a session that closes cleanly after a failed one says nothing */
	nvrm_fake_uvm_reset();
	m = session(clients[0]);
	CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_OK);
	CHECK_STR(err, "");
	teardown();
}

/* A channel that still has work is drained before it is unregistered, or
 * the call is refused with the drain's own error and nothing is changed. */
static void
test_unregister_drains(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_managed_info info = { 0 };

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	ch->submitted++;		/* a launch that never finishes */
	nvrm_fake_uvm_log_clear();
	CHECK_EQ(nvrm_managed_chan_unregister(m, ch), NVRM_E_BUSY);
	CHECK(strstr(nvrm_managed_errmsg(m), "did not drain") != NULL);
	EXPECT_LOG();			/* the module was not asked */
	CHECK(ch->managed == m);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.channels, 1);
	/* a fork child does not own the session: it is refused before any
	 * wait, however much work the parent has in flight */
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_managed_chan_unregister(m, ch), NVRM_E_DENIED);
	CHECK(strstr(nvrm_managed_errmsg(m), "did not open") != NULL);
	nvrm_getpid_hook = NULL;
	EXPECT_LOG();
	CHECK(ch->managed == m);
	/* the work ends: the same call goes through */
	ch->submitted--;
	CHECK_EQ(nvrm_managed_chan_unregister(m, ch), NVRM_OK);
	CHECK(ch->managed == NULL);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.channels, 0);
	/* a channel that died is not waited for */
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_OK);
	ch->submitted++;
	ch->state = NVRM_CHAN_DEAD;
	CHECK_EQ(nvrm_managed_chan_unregister(m, ch), NVRM_OK);
	ch->state = NVRM_CHAN_ALIVE;
	ch->completed = ch->submitted;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* A candidate address the CPU refuses is skipped; the allocation that goes
 * on to succeed leaves no message of the skipped one. */
static void
test_alloc_clears_skip_message(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info ri;
	uint64_t page = (uint64_t)getpagesize();
	int rc;

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	nvrm_fake_uvm_log_clear();
	nvrm_fake_uvm_fail(OP(RANGE_MAP), 1, NVRM_FAKE_UVM_FAIL_BUSY);
	ri = alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_OK);
	{
		int got[LOG_MAX];
		unsigned n = get_log(got), k, tried = 0;

		for (k = 0; k < n; k++)
			tried += got[k] == -OP(RANGE_MAP);
		CHECK_EQ(tried, 1);	/* a candidate really was skipped */
	}
	CHECK_STR(nvrm_managed_errmsg(m), "");
	CHECK_EQ(nvrm_managed_free(m, ri.addr), NVRM_OK);
	/* and a search that does end keeps its message */
	nvrm_fake_uvm_fail(OP(RANGE_MAP), 1, NVRM_FAKE_UVM_FAIL_BUSY |
	    NVRM_FAKE_UVM_FAIL_STICKY);
	alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_E_BUSY);
	CHECK(strstr(nvrm_managed_errmsg(m), "no free address") != NULL);
	nvrm_fake_uvm_reset();
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

/* A busy module is its own answer of the public calls, kept as it is: not an
 * I/O error, and not an occupied address that the placement skips. */
static void
test_busy_module(void)
{
	nvrm_managed_params p = { 0, 0 };
	nvrm_managed *m = NULL;
	nvrm_managed_range_info ri;
	char err[NVRM_MANAGED_ERRLEN];
	uint64_t page = (uint64_t)getpagesize();
	int rc;

	setup(1);
	nvrm_fake_uvm_fail(OP(INITIALIZE), 1, NVRM_FAKE_UVM_FAIL_AGAIN);
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_E_AGAIN);
	CHECK(m == NULL);
	CHECK(strstr(err, "repeat the call") != NULL);
	expect_clean();
	CHECK_STR(nvrm_error_id(NVRM_E_AGAIN), "try_again");
	/* the repeated call goes through, and so does a range */
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	nvrm_fake_uvm_log_clear();
	nvrm_fake_uvm_fail(OP(RANGE_MAP), 1, NVRM_FAKE_UVM_FAIL_AGAIN);
	ri = alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_E_AGAIN);
	CHECK(strstr(nvrm_managed_errmsg(m), "repeat the call") != NULL);
	EXPECT_LOG(-OP(RANGE_MAP));	/* one try: no other address was tried */
	ri = alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_OK);
	CHECK_EQ(nvrm_managed_free(m, ri.addr), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* The public flags become the module's flags, bit for bit; anything else is
 * refused before the device is touched. */
static void
test_init_flags(void)
{
	static const struct {
		uint32_t	flags;
		uint64_t	want;
	} ok[] = {
		/* zero last: the node's record holds the flag of the case
		 * before, so a flag that is not sent shows */
		{ NVRM_MANAGED_DISABLE_HMM, NVRM_UVM_INIT_DISABLE_HMM },
		{ NVRM_MANAGED_MULTI_PROCESS, NVRM_UVM_INIT_MULTI_PROCESS },
		{ NVRM_MANAGED_DISABLE_HMM | NVRM_MANAGED_MULTI_PROCESS,
		    NVRM_UVM_INIT_DISABLE_HMM | NVRM_UVM_INIT_MULTI_PROCESS },
		{ 0, 0 },
	};
	static const uint32_t bad[] = { 0x4, 0x8, 0x80000000u, 0xffffffffu,
	    NVRM_MANAGED_DISABLE_HMM | 0x4,
	    NVRM_MANAGED_DISABLE_HMM | NVRM_MANAGED_MULTI_PROCESS | 0x100 };
	nvrm_managed_params p;
	nvrm_managed *m;
	char err[NVRM_MANAGED_ERRLEN];
	unsigned i;

	setup(1);
	for (i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
		m = NULL;
		p = (nvrm_managed_params){ .flags = ok[i].flags };
		nvrm_fake_uvm_log_clear();
		CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err,
		    sizeof(err)), NVRM_OK);
		CHECK_EQ(ustats().init_flags, ok[i].want);
		EXPECT_LOG(OP(NODE_OPEN), OP(INITIALIZE), OP(MM_BIND));
		CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	}
	/* sizes with good flags, and a missing parameter block */
	p = (nvrm_managed_params){ .size = 4, .flags = NVRM_MANAGED_DISABLE_HMM };
	m = NULL;
	nvrm_fake_uvm_log_clear();
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_E_INVAL);
	CHECK(m == NULL);
	p.size = sizeof(p);
	CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err, sizeof(err)),
	    NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	CHECK_EQ(nvrm_managed_open(clients[0], NULL, &m, err, sizeof(err)),
	    NVRM_E_INVAL);
	/* the unknown ones, alone and next to known ones */
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		p = (nvrm_managed_params){ .flags = bad[i] };
		m = (nvrm_managed *)(uintptr_t)1;
		nvrm_fake_uvm_log_clear();
		CHECK_EQ(nvrm_managed_open(clients[0], &p, &m, err,
		    sizeof(err)), NVRM_E_INVAL);
		CHECK(m == NULL);
		CHECK(strstr(err, "unknown flag") != NULL);
		EXPECT_LOG();
		expect_clean();
	}
	teardown();
}

/* A handle that is closed already is refused with a message in err: a caller
 * that prints err prints why, not what the buffer held before. */
static void
test_close_closed_message(void)
{
	nvrm_managed *m;
	char err[NVRM_MANAGED_ERRLEN] = "an older message";
	char none[2] = { 'x', 'y' };

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, err, sizeof(err)), NVRM_E_INVAL);
	CHECK_STR(err, nvrm_managed_errmsg(m));
	CHECK(strstr(err, "closed") != NULL);
	/* no room for a message: none is written */
	CHECK_EQ(nvrm_managed_close(m, none, 0), NVRM_E_INVAL);
	CHECK(none[0] == 'x' && none[1] == 'y');
	/* no session at all is no error, and has no message */
	(void)strlcpy(err, "an older message", sizeof(err));
	CHECK_EQ(nvrm_managed_close(NULL, err, sizeof(err)), NVRM_OK);
	CHECK_STR(err, "");
	teardown();
}

/* The transport's UUID query, watched: whether the client was locked. */
static const nvrm_uvm_ops *watched_ops;
static nvrm_client *watched_client;
static int uuid_queries, uuid_unlocked;

/* Another thread, which tries the lock: the thread that holds it could take
 * it again. */
static void *
try_client_lock(void *arg)
{
	nvrm_client *cl = arg;

	if (pthread_mutex_trylock(&cl->errlock) == 0) {
		uuid_unlocked++;
		(void)pthread_mutex_unlock(&cl->errlock);
	}
	return (NULL);
}

static int
watch_gpu_uuid(nvrm_bclient *c, uint8_t uuid[16], char *err, size_t errlen)
{
	pthread_t t;

	uuid_queries++;
	CHECK_EQ(pthread_create(&t, NULL, try_client_lock, watched_client), 0);
	CHECK_EQ(pthread_join(t, NULL), 0);
	return (watched_ops->gpu_uuid(c, uuid, err, errlen));
}

/* The query may make a subdevice on the client's device, and so does the
 * client's first channel, under the client's lock: the RM allows one, so the
 * query holds that lock too. */
static void
test_uuid_holds_client(void)
{
	const nvrm_mem_ops *saved;
	nvrm_mem_ops mops;
	nvrm_uvm_ops uvm;
	nvrm_managed *m;

	setup(1);
	watched_client = clients[0];
	saved = clients[0]->mops;
	watched_ops = saved->uvm;
	uvm = *watched_ops;
	uvm.gpu_uuid = watch_gpu_uuid;
	mops = *saved;
	mops.uvm = &uvm;
	uuid_queries = uuid_unlocked = 0;
	clients[0]->mops = &mops;
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	CHECK_EQ(uuid_queries, 1);
	CHECK_EQ(uuid_unlocked, 0);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	clients[0]->mops = saved;
	expect_clean();
	teardown();
}

enum { GATED_VA = 0x1000 };
static nvrm_chan *gated_ch;
static int gated_rc[NVRM_FAKE_UVM_OP__COUNT];

/* The submit of another thread, made at the moment the module is asked to
 * unmap or to unregister. */
static void
submit_in_call(int op)
{
	nvrm_gp_entry e = { .va = GATED_VA, .dwords = 1 };
	nvrm_submit_result r = { 0 };

	if (op == OP(RANGE_UNMAP) || op == OP(CHAN_UNREGISTER))
		gated_rc[op] = nvrm_chan_submit(gated_ch, &e, 1, NULL, &r);
}

/* A call that drained a channel keeps further submits out until it has
 * unmapped or unregistered, and a drain that does not end holds nothing. */
static void
test_drain_gates_submits(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_managed_range_info ri;

	setup(1);
	memset(gated_rc, 0, sizeof(gated_rc));
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	gated_ch = ch;
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	ri = alloc_range(m, 4096, 0, NULL);
	nvrm_fake_uvm_hook = submit_in_call;
	CHECK_EQ(nvrm_managed_free(m, ri.addr), NVRM_OK);
	CHECK_EQ(gated_rc[OP(RANGE_UNMAP)], NVRM_E_BUSY);
	CHECK_EQ(ch->hold, 0);
	CHECK_EQ(nvrm_managed_chan_unregister(m, ch), NVRM_OK);
	CHECK_EQ(gated_rc[OP(CHAN_UNREGISTER)], NVRM_E_BUSY);
	CHECK_EQ(ch->hold, 0);
	nvrm_fake_uvm_hook = NULL;
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_OK);
	ch->submitted++;		/* a launch that never finishes */
	CHECK_EQ(nvrm_managed_chan_unregister(m, ch), NVRM_E_BUSY);
	CHECK_EQ(ch->hold, 0);
	ch->submitted--;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

enum { JOIN_POLL_US = 1000 };
static int queued_rc = -1;
static uint64_t queued_accepted = 1;

static void *
queued_submit(void *arg)
{
	nvrm_gp_entry e = { .va = GATED_VA, .dwords = 1 };
	nvrm_submit_result r = { 0 };

	queued_rc = nvrm_chan_submit(arg, &e, 1, NULL, &r);
	queued_accepted = r.accepted;
	return (NULL);
}

/* A submit that is queued for its turn when a drain takes the channel is
 * refused when it wakes, also after the hold is given back. */
static void
test_queued_submit_refused(void)
{
	nvrm_chan_waiter front = { 0 };
	nvrm_chan *ch;
	pthread_t t;
	uint64_t point;
	int joined = 0;

	setup(1);
	ch = make_chan(clients[0]);
	queued_rc = -1;
	queued_accepted = 1;
	(void)pthread_mutex_lock(&ch->lock);
	nvrm_chan_queue_join(ch, &front);
	(void)pthread_mutex_unlock(&ch->lock);
	CHECK_EQ(pthread_create(&t, NULL, queued_submit, ch), 0);
	while (!joined) {
		(void)pthread_mutex_lock(&ch->lock);
		joined = ch->q_tail != &front;
		(void)pthread_mutex_unlock(&ch->lock);
		usleep(JOIN_POLL_US);
	}
	CHECK_EQ(nvrm_chan_hold(ch, &point), 1);
	nvrm_chan_unhold(ch, 1);
	(void)pthread_mutex_lock(&ch->lock);
	nvrm_chan_queue_leave(ch, &front);
	(void)pthread_mutex_unlock(&ch->lock);
	CHECK_EQ(pthread_join(t, NULL), 0);
	CHECK_EQ(queued_rc, NVRM_E_BUSY);
	CHECK_EQ(queued_accepted, 0);
	CHECK_EQ(ch->submitted, point);
	teardown();
}

/* Several drains of one channel count their holds, and both ways of giving
 * them back (the end of the call, the drop of the record) give back all. */
static void
test_holds_are_counted(void)
{
	nvrm_managed *m;
	nvrm_chan *ch, *dead;
	nvrm_managed_chan *c, *d;

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	dead = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	CHECK_EQ(nvrm_managed_chan_register(m, dead), NVRM_OK);
	/* a channel that died is not held: the release skips it */
	dead->state = NVRM_CHAN_DEAD;
	d = m->gpus->chans;
	c = d->next;
	CHECK(d->ch == dead);
	CHECK(c->ch == ch);
	CHECK_EQ(nvrm_managed_drain(m), NVRM_OK);
	CHECK_EQ(nvrm_managed_drain(m), NVRM_OK);
	CHECK_EQ(c->held, 2);
	CHECK_EQ(m->nheld, 2);
	CHECK_EQ(ch->hold, 2);
	CHECK_EQ(dead->hold, 0);
	CHECK_EQ(d->held, 0);
	nvrm_managed_resume(m);
	CHECK_EQ(d->held, 0);
	CHECK_EQ(c->held, 0);
	CHECK_EQ(m->nheld, 0);
	CHECK_EQ(ch->hold, 0);
	/* the record goes with holds on it: the channel is free again */
	CHECK_EQ(nvrm_managed_drain(m), NVRM_OK);
	CHECK_EQ(nvrm_managed_drain(m), NVRM_OK);
	CHECK_EQ(nvrm_managed_chan_unregister(m, ch), NVRM_OK);
	CHECK_EQ(m->nheld, 0);
	CHECK_EQ(ch->hold, 0);
	dead->state = NVRM_CHAN_ALIVE;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}
