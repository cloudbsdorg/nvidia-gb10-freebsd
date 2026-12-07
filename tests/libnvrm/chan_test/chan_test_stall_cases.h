/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_stall_cases.h - 8 test cases: stall_per_channel, stalled_doorbell, release_segment_reuse, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

/*
 * The stall is per channel: the second doorbell of a channel is the one that
 * is not answered, whatever the other channels did before.
 */
static void
test_stall_per_channel(void)
{
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = 100000000ULL };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e[2];
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *a, *b;

	setenv("NVRM_FAKE_FAIL", "stall", 1);
	a = setup_nops(&cl, &pb, 2, e);
	b = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	/* channel a: the first doorbell runs; channel b: three doorbells in a
	 * row, so the count of b, not the count of the process, picks the
	 * second one */
	CHECK_EQ(nvrm_chan_submit(a, e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(a, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_submit(b, e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(b, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_submit(b, e + 1, 1, &o, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(b, r.point, 100000000ULL), NVRM_E_TIMEOUT);
	/* channel a's second doorbell is not answered either */
	CHECK_EQ(nvrm_chan_submit(a, e + 1, 1, &o, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(a, r.point, 100000000ULL), NVRM_E_TIMEOUT);
	/* a third doorbell runs the engine, which finishes what was stalled */
	CHECK_EQ(nvrm_chan_submit(a, e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(a, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(b, 2, 0), NVRM_OK);
	unsetenv("NVRM_FAKE_FAIL");
	nvrm_chan_destroy(b);
	nvrm_chan_destroy(a);
	buf_release(cl, &pb);
	teardown(cl);
}

/*
 * The injected stall: the engine does not start for the second doorbell, so
 * the work published for it is not answered and the wait runs into its
 * deadline.  The next doorbell starts the engine, which picks the stalled
 * work up with it.
 */
static void
test_stalled_doorbell(void)
{
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = 100000000ULL };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e[2];
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	setenv("NVRM_FAKE_FAIL", "stall", 1);
	ch = setup_nops(&cl, &pb, 2, e);
	/* the first doorbell starts the engine */
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	/* the second one does not: the wait runs into its deadline */
	CHECK_EQ(nvrm_chan_submit(ch, e + 1, 1, &o, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 100000000ULL), NVRM_E_TIMEOUT);
	CHECK(strstr(nvrm_client_errmsg(cl), "timed out") != NULL);
	/* the third doorbell starts the engine and the stalled work runs */
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, 2, 0), NVRM_OK);
	unsetenv("NVRM_FAKE_FAIL");
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* A release segment is read by the GPU after GP_GET passes its ring slot.
 * With GP_GET moving at the fetch and the pushbuffer running later, a full
 * ring of single-element batches must not hand the segment of a release that
 * has not run to a new batch. */
static void
test_release_segment_reuse(void)
{
	nvrm_gp_entry e[3];
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	uint32_t before[NVRM_RELEASE_SEG_DWORDS], after[NVRM_RELEASE_SEG_DWORDS];
	unsigned i, space = 99;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	ch = setup_nops(&cl, &pb, 3, e);
	nvrm_fake_chan_manual(1);
	nvrm_fake_chan_lag(1);
	for (i = 0; i < 3; i++)
		CHECK_EQ(submit_now(ch, e, 1, &r), NVRM_OK);
	CHECK_EQ(r.point, 3);
	for (i = 0; i < 4; i++)
		CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_get, 3);
	CHECK_EQ(st.completed, 0);
	read_segment(ch, 1, before);
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
	CHECK_EQ(space, 0);
	CHECK_EQ(submit_now(ch, e, 3, &r), NVRM_E_TIMEOUT);
	CHECK_EQ(r.accepted, 0);
	read_segment(ch, 1, after);
	CHECK(memcmp(before, after, sizeof(before)) == 0);
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
	CHECK_EQ(space, 0);
	drain(ch, 12);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
	CHECK_EQ(space, 6);
	CHECK_EQ(submit_now(ch, e, 3, &r), NVRM_OK);
	CHECK_EQ(r.accepted, 3);
	drain(ch, 12);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* A read of the ring that fails leaves the entry where it is: the ring
 * position does not move past an entry the GPU never saw, and the entry
 * runs once the read works again. */
static void
test_fetch_read_failure(void)
{
	nvrm_gp_entry e[2];
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_fake_chan_counts_t counts;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	ch = setup_nops(&cl, &pb, 2, e);
	nvrm_fake_chan_manual(1);
	nvrm_fake_chan_lag(1);
	CHECK_EQ(submit_now(ch, e, 2, &r), NVRM_OK);
	CHECK_EQ(r.accepted, 2);
	/* the read of the ring fails: the entry stays in the ring */
	nvrm_fake_chan_read_fail(1);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_get, 0);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.entries, 0);
	/* the read works again: every ring entry runs, once */
	nvrm_fake_chan_read_fail(0);
	drain(ch, 8);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.entries, 3);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_get, 3);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* The space a batch may use depends on the releases that have run, so a
 * submit that waits for space waits for the progress semaphore: it wakes
 * when the semaphore advances. */
static void
test_submit_waits_for_space(void)
{
	nvrm_gp_entry e[3];
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = UINT64_MAX };
	nvrm_submit_result r = { .size = sizeof(r) };
	submit_arg a;
	pthread_t tid;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i;

	ch = setup_nops(&cl, &pb, 3, e);
	nvrm_fake_chan_manual(1);
	nvrm_fake_chan_lag(1);
	for (i = 0; i < 3; i++)
		CHECK_EQ(submit_now(ch, e, 1, &r), NVRM_OK);
	CHECK_EQ(r.point, 3);
	for (i = 0; i < 4; i++)
		CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	/* the ring is full of the three batches: the submit below waits for
	 * the releases to run */
	a.ch = ch;
	a.e = e;
	a.n = 3;
	a.o = &o;
	submit_start(&tid, &a);
	wait_queued(ch, 1);
	/* the fake runs the releases: the semaphore advances and the waiter
	 * wakes with room for the rest */
	drain(ch, 12);
	submit_join(tid, &a);
	CHECK_EQ(a.rc, NVRM_OK);
	CHECK_EQ(a.r.accepted, 3);
	drain(ch, 12);
	CHECK_EQ(nvrm_chan_wait(ch, a.r.point, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* A backend that cannot forget a channel cannot take one: the core would
 * have no way to drop the record of a channel whose destroy was refused. */
static void
test_create_without_forget(void)
{
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	const nvrm_backend_ops *saved;
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_chan *ch = (nvrm_chan *)(uintptr_t)1;
	nvrm_client *cl;

	setup();
	cl = open_client();
	saved = cl->ops;
	co = nvrm_fake_chan_ops;
	co.forget = NULL;
	be = *saved;
	be.chan = &co;
	cl->ops = &be;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "forget") != NULL);
	co.forget = nvrm_fake_chan_ops.forget;
	co.destroy = NULL;
	cl->ops = &be;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "destroy") != NULL);
	co.destroy = nvrm_fake_chan_ops.destroy;
	co.quiesce = NULL;
	cl->ops = &be;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "quiesce") != NULL);
	cl->ops = saved;
	teardown(cl);
}

/* A fork child owns no backend record: the close of a client whose channel
 * destroy was refused makes no device call at all.  It forgets the record
 * (a local operation), so the fake backend keeps no record that points at
 * the core record the child freed: its auto scan would use it after free. */
static void
test_fork_child_release_held(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_gp_entry e;
	nvrm_submit_result r = { .size = sizeof(r) };
	test_buf pb;
	nvrm_client *cl, *other;
	nvrm_chan *ch, *och;
	unsigned calls;

	setup();
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	destroy_fails = 1;
	nvrm_chan_destroy(ch);
	destroy_fails = 0;
	CHECK_EQ(destroy_calls, 1);
	CHECK_EQ(forget_calls, 0);
	calls = backend_calls;
	nvrm_getpid_hook = other_pid;
	nvrm_client_close(cl);
	CHECK_EQ(backend_calls, calls);
	CHECK_EQ(quiesce_calls, 0);
	CHECK_EQ(forget_calls, 1);
	nvrm_getpid_hook = NULL;
	CHECK_EQ(nvrm_fake_chan_count(), 0);
	/* The fake still runs: the auto scan finds no stale record. */
	other = open_client();
	och = make_chan(other, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(nvrm_fake_chan_count(), 1);
	CHECK_EQ(buf_init(other, &pb, 4096), NVRM_OK);
	make_nops(&pb, 1);
	e = buf_entry(&pb, 0, 0);
	CHECK_EQ(nvrm_chan_submit(och, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(och, r.point, UINT64_MAX), NVRM_OK);
	nvrm_chan_destroy(och);
	buf_release(other, &pb);
	nvrm_client_close(other);
	teardown(NULL);
}

/* The fake engine runs the channels of the calling process only: another
 * process's client opened under a different pid is not scanned or stepped. */
static void
test_fork_child_scan(void)
{
	nvrm_gp_entry e, ec;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_chan_counts_t counts;
	test_buf pb, pbc;
	nvrm_client *cl, *child;
	nvrm_chan *ch, *cch;

	ch = setup_nops(&cl, &pb, 1, &e);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	nvrm_fake_chan_manual(0);
	nvrm_getpid_hook = other_pid;
	child = open_client();
	cch = make_chan(child, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(child, &pbc, 4096), NVRM_OK);
	make_nops(&pbc, 1);
	ec = buf_entry(&pbc, 0, 0);
	CHECK_EQ(nvrm_chan_submit(cch, &ec, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(cch, r.point, 0), NVRM_OK);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.entries, 0);
	CHECK_EQ(nvrm_fake_chan_step(ch, 4), NVRM_E_DENIED);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.entries, 0);
	nvrm_chan_destroy(cch);
	buf_release(child, &pbc);
	nvrm_client_close(child);
	nvrm_getpid_hook = NULL;
	CHECK_EQ(nvrm_fake_chan_step(ch, 4), NVRM_OK);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.entries, 2);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

typedef struct race_arg {
	nvrm_chan	*ch;
	int		kind;
} race_arg;
