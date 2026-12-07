/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_incomplete_cases.h - 4 test cases: incomplete_limits, ticket_order, waiter_wake, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

static void
test_incomplete_limits(void)
{
	nvrm_gp_entry e[7];
	nvrm_submit_opts o = { .timeout_ns = 0 };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 7);
	for (i = 0; i < 7; i++)
		e[i] = buf_entry(&pb, i, i < 6 ? NVRM_GP_INCOMPLETE : 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, e, 7, &o, &r), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "starting at element 0") != NULL);
	CHECK_EQ(r.accepted, 0);
	CHECK_EQ(r.point, 0);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_put, 0);
	CHECK_EQ(st.submitted, 0);
	CHECK(((uint32_t *)ch->cpu)[0] == 0);

	for (i = 0; i < 6; i++)
		e[i] = buf_entry(&pb, i, i < 5 ? NVRM_GP_INCOMPLETE : 0);
	CHECK_EQ(nvrm_chan_submit(ch, e, 6, NULL, &r), NVRM_OK);
	CHECK_EQ(r.accepted, 6);
	decode_ring(ch, 6, &e[6].va, &e[6].dwords);
	CHECK_EQ(e[6].dwords, NVRM_RELEASE_DWORDS);
	drain(ch, 7);
	CHECK_EQ(nvrm_chan_wait(ch, 1, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

typedef struct order_watch {
	nvrm_chan	*ch;
	const test_buf	*a_buf, *b_buf;
	const submit_arg *a, *b;
	unsigned	seen_a, seen_b;
	int		b_before_a;
} order_watch;

static void
order_step(order_watch *w)
{
	nvrm_chan_status st = { .size = sizeof(st) };
	uint64_t va;
	uint32_t dwords;

	CHECK_EQ(nvrm_chan_status_get(w->ch, &st), NVRM_OK);
	if (st.gp_get == st.gp_put)
		return;
	decode_ring(w->ch, st.gp_get, &va, &dwords);
	if (va >= w->a_buf->va && va < w->a_buf->va + w->a_buf->bytes) {
		CHECK_EQ(va, w->a_buf->va + w->seen_a * 16);
		w->seen_a++;
	}
	if (va >= w->b_buf->va && va < w->b_buf->va + w->b_buf->bytes) {
		if (__atomic_load_n(&w->a->phase, __ATOMIC_ACQUIRE) != 2)
			w->b_before_a = 1;
		CHECK_EQ(va, w->b_buf->va + w->seen_b * 16);
		w->seen_b++;
	}
	CHECK_EQ(nvrm_fake_chan_step(w->ch, 1), NVRM_OK);
}

static void
require_two_done(submit_arg *a, submit_arg *b)
{
	if (__atomic_load_n(&a->phase, __ATOMIC_ACQUIRE) != 2 ||
	    __atomic_load_n(&b->phase, __ATOMIC_ACQUIRE) != 2) {
		CHECK(0 && "both ticketed submits must finish");
		exit(1);
	}
}

/* f: a later one-element submit cannot pass an earlier six-element waiter. */
static void
test_ticket_order(void)
{
	nvrm_gp_entry first[4], ea[6], eb[1];
	nvrm_chan_status st = { .size = sizeof(st) };
	submit_arg a = { .n = 6 }, b = { .n = 1 };
	pthread_t ta, tb;
	test_buf initial, abuf, bbuf;
	nvrm_client *cl;
	order_watch w;
	unsigned i;

	setup();
	cl = open_client();
	w.ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &initial, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &abuf, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &bbuf, 4096), NVRM_OK);
	make_nops(&initial, 6);
	make_nops(&abuf, 6);
	make_nops(&bbuf, 1);
	for (i = 0; i < 4; i++)
		first[i] = buf_entry(&initial, i, 0);
	for (i = 0; i < 6; i++)
		ea[i] = buf_entry(&abuf, i, i < 2 ? NVRM_GP_INCOMPLETE : 0);
	eb[0] = buf_entry(&bbuf, 0, 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(w.ch, first, 4, NULL, &(nvrm_submit_result){
	    .size = sizeof(nvrm_submit_result) }), NVRM_OK);
	a = (submit_arg){ .ch = w.ch, .e = ea, .n = 6 };
	b = (submit_arg){ .ch = w.ch, .e = eb, .n = 1 };
	submit_start(&ta, &a);
	wait_queued(w.ch, 1);
	submit_start(&tb, &b);
	wait_queued(w.ch, 2);
	usleep(20000);
	CHECK_EQ(__atomic_load_n(&a.phase, __ATOMIC_ACQUIRE), 1);
	CHECK_EQ(__atomic_load_n(&b.phase, __ATOMIC_ACQUIRE), 1);
	CHECK_EQ(nvrm_chan_status_get(w.ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_put, 5);
	w.a_buf = &abuf;
	w.b_buf = &bbuf;
	w.a = &a;
	w.b = &b;
	w.seen_a = w.seen_b = 0;
	w.b_before_a = 0;
	for (i = 0; i < 10000 && (a.phase != 2 || b.phase != 2); i++) {
		order_step(&w);
		usleep(1000);
	}
	require_two_done(&a, &b);
	submit_join(ta, &a);
	submit_join(tb, &b);
	for (i = 0; i < 32 && (w.seen_a < 6 || w.seen_b < 1); i++)
		order_step(&w);
	CHECK_EQ(a.rc, NVRM_OK);
	CHECK_EQ(b.rc, NVRM_OK);
	CHECK_EQ(w.seen_a, 6);
	CHECK_EQ(w.seen_b, 1);
	CHECK_EQ(w.b_before_a, 0);
	drain(w.ch, 8);
	nvrm_chan_destroy(w.ch);
	buf_release(cl, &bbuf);
	buf_release(cl, &abuf);
	buf_release(cl, &initial);
	teardown(cl);
}

/* g: fake progress broadcasts wake a waiter even with a ten-second slice. */
static void
test_waiter_wake(void)
{
	nvrm_gp_entry first[6], next[1];
	nvrm_submit_result r = { .size = sizeof(r) };
	submit_arg a;
	pthread_t tid;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t elapsed;
	unsigned i;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 7);
	for (i = 0; i < 6; i++)
		first[i] = buf_entry(&pb, i, 0);
	next[0] = buf_entry(&pb, 6, 0);
	nvrm_fake_chan_manual(1);
	nvrm_chan_slice_ns = 10000000000ULL;
	CHECK_EQ(nvrm_chan_submit(ch, first, 6, NULL, &r), NVRM_OK);
	a = (submit_arg){ .ch = ch, .e = next, .n = 1 };
	submit_start(&tid, &a);
	wait_queued(ch, 1);
	usleep(20000);
	/* the room for the next entry comes when the release of the batch that
	 * holds the ring has run: the seven entries of that batch */
	elapsed = step_and_wait(ch, 7, 2000, &a);
	if (a.phase != 2) {
		CHECK(0 && "the waiter did not wake");
		exit(1);
	}
	submit_join(tid, &a);
	CHECK_EQ(a.rc, NVRM_OK);
	CHECK(elapsed < 2000000000ULL);
	drain(ch, 8);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

static int events[64];
static unsigned nevents;
static uint32_t *event_ring;
static uint64_t event_va;
static unsigned event_index;

static void
record_event(int event)
{
	if (event == NVRM_CHAN_EV_BARRIER_NORMAL) {
		CHECK_EQ(event_ring[event_index * 2], nvrm_gp_entry0(event_va));
		CHECK_EQ(nvrm_gp_decode_va(event_ring[event_index * 2],
		    event_ring[event_index * 2 + 1]), event_va);
	}
	if (nevents < sizeof(events) / sizeof(events[0]))
		events[nevents] = event;
	nevents++;
}

static void
check_events(const int *want, unsigned n)
{
	unsigned i;

	CHECK_EQ(nevents, n);
	for (i = 0; i < n && i < nevents; i++)
		CHECK_EQ(events[i], want[i]);
}

static void
reset_events(nvrm_chan *ch, uint64_t va, unsigned index)
{
	nevents = 0;
	event_ring = (uint32_t *)((char *)ch->cpu +
	    NVRM_CHAN_RING_OFF(ch->entries));
	event_va = va;
	event_index = index;
}

/* h: stores precede barrier 1, USERD, barrier 2 and the doorbell. */
static void
test_flush_order(void)
{
	nvrm_gp_entry e[1];
	nvrm_submit_opts o = { .size = sizeof(o), .flags = NVRM_SUBMIT_NO_KICK,
	    .timeout_ns = UINT64_MAX };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_chan_counts_t counts;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint32_t *release;
	static const int submit_seq[] = { NVRM_CHAN_EV_BARRIER_NORMAL,
	    NVRM_CHAN_EV_GP_PUT, NVRM_CHAN_EV_BARRIER_DEVICE,
	    NVRM_CHAN_EV_DOORBELL };
	static const int no_kick_seq[] = { NVRM_CHAN_EV_BARRIER_NORMAL,
	    NVRM_CHAN_EV_GP_PUT, NVRM_CHAN_EV_BARRIER_DEVICE };
	static const int kick_seq[] = { NVRM_CHAN_EV_BARRIER_DEVICE,
	    NVRM_CHAN_EV_DOORBELL };

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 2);
	e[0] = buf_entry(&pb, 0, 0);
	nvrm_fake_chan_manual(1);
	nvrm_barrier_hook = record_event;
	nvrm_fake_chan_event_hook = record_event;
	reset_events(ch, e[0].va, 0);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_OK);
	check_events(submit_seq, 4);
	release = (uint32_t *)((char *)ch->cpu +
	    NVRM_CHAN_SEG_OFF(ch->entries, 1));
	CHECK_EQ(release[5] & NVRM_SEM_WFI, NVRM_SEM_WFI);
	CHECK_EQ(release[5] & NVRM_SEM_PAYLOAD_64, NVRM_SEM_PAYLOAD_64);
	drain(ch, 2);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);

	e[0] = buf_entry(&pb, 1, 0);
	reset_events(ch, e[0].va, 2);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &o, &r), NVRM_OK);
	check_events(no_kick_seq, 3);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(ch).entries, 3);
	reset_events(ch, e[0].va, 2);
	CHECK_EQ(nvrm_chan_kick(ch), NVRM_OK);
	check_events(kick_seq, 2);
	CHECK_EQ(nvrm_chan_kick(ch), NVRM_OK);
	check_events(kick_seq, 2);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.doorbells, 2);
	drain(ch, 2);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}
