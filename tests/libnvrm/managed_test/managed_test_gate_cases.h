/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_gate_cases.h - the UUID query that must hold the client, the
 * gate of a drain against submits, and the queued answers.  Included by
 * managed_test.c after managed_test_followup_cases.h; not a file of its own.
 */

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
