/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_create_cases_2.h - 4 test cases: create_failures, lifetime, ticket_timeout, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

/* n: every create failure, including the backend itself, unwinds fully. */
static void
test_create_failures(void)
{
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	const nvrm_backend_ops *saved;
	nvrm_client_stats baseline;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned n;
	int op, rc;

	setup();
	cl = open_client();
	baseline = client_stats(cl);
	for (n = 1; n < 24; n++) {
		ch = (nvrm_chan *)(uintptr_t)1;
		fail_calloc_at(n);
		rc = nvrm_chan_create(cl, &p, &ch);
		fail_calloc_at(0);
		if (rc == NVRM_OK) {
			CHECK(ch != NULL);
			nvrm_chan_destroy(ch);
			break;
		}
		CHECK_EQ(rc, NVRM_E_NOMEM);
		CHECK(ch == NULL);
		CHECK(nvrm_client_errmsg(cl)[0] != '\0');
		check_live_stats(cl, &baseline);
	}
	CHECK(n > 1 && n < 24);
	check_live_stats(cl, &baseline);

	for (op = NVRM_FAKE_OP_VA_RESERVE; op <= NVRM_FAKE_OP_MAP_CPU; op++) {
		if (op == NVRM_FAKE_OP_REGISTER)
			continue;
		ch = (nvrm_chan *)(uintptr_t)1;
		nvrm_fake_mem_fail(op, 1);
		CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_RM);
		CHECK(ch == NULL);
		CHECK(strstr(nvrm_client_errmsg(cl), "injected") != NULL);
		check_live_stats(cl, &baseline);
	}

	saved = cl->ops;
	co = nvrm_fake_chan_ops;
	co.create = reject_create;
	be = *saved;
	be.chan = &co;
	cl->ops = &be;
	ch = (nvrm_chan *)(uintptr_t)1;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_RM);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "channel create") != NULL);
	check_live_stats(cl, &baseline);
	cl->ops = saved;

	/* the fake backend's own injected refusal: the create is refused
	 * with a message of its own, so a caller that reads the reason sees
	 * it */
	setenv("NVRM_FAKE_FAIL", "chancreate", 1);
	ch = (nvrm_chan *)(uintptr_t)1;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_RM);
	unsetenv("NVRM_FAKE_FAIL");
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "the channel create failed "
	    "(injected)") != NULL);
	check_live_stats(cl, &baseline);

	/* the injected refusal of the copy class on a graphics channel: a
	 * graphics channel with the copy engine is refused with
	 * NVRM_E_NOTSUP, and the same engines without the copy engine, and
	 * the copy engine alone, are not */
	{
		nvrm_chan_params gp = { .size = sizeof(gp),
		    .engines = NVRM_ENG_3D | NVRM_ENG_COMPUTE | NVRM_ENG_COPY };

		setenv("NVRM_FAKE_FAIL", "nocopygraphics", 1);
		ch = (nvrm_chan *)(uintptr_t)1;
		CHECK_EQ(nvrm_chan_create(cl, &gp, &ch), NVRM_E_NOTSUP);
		CHECK(ch == NULL);
		CHECK(strstr(nvrm_client_errmsg(cl), "cannot be bound on a "
		    "graphics channel (injected)") != NULL);
		check_live_stats(cl, &baseline);
		gp.engines = NVRM_ENG_3D | NVRM_ENG_COMPUTE;
		CHECK_EQ(nvrm_chan_create(cl, &gp, &ch), NVRM_OK);
		nvrm_chan_destroy(ch);
		gp.engines = NVRM_ENG_COPY;
		CHECK_EQ(nvrm_chan_create(cl, &gp, &ch), NVRM_OK);
		nvrm_chan_destroy(ch);
		unsetenv("NVRM_FAKE_FAIL");
		check_live_stats(cl, &baseline);
	}

	/* another injected failure does not refuse the create: only the
	 * channel-create mode does */
	setenv("NVRM_FAKE_FAIL", "nogpu", 1);
	ch = NULL;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	unsetenv("NVRM_FAKE_FAIL");
	CHECK(ch != NULL);
	nvrm_chan_destroy(ch);
	check_live_stats(cl, &baseline);
	teardown(cl);
}

/* o: repeated publication, execution, waiting and teardown do not leak. */
static void
test_lifetime(void)
{
	nvrm_gp_entry e;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_client_stats baseline, final;
	nvrm_fake_chan_counts_t counts;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i;

	setup();
	cl = open_client();
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	baseline = client_stats(cl);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	make_nops(&pb, 1);
	e = buf_entry(&pb, 0, 0);
	for (i = 0; i < 100000; i++) {
		CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
		CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	}
	CHECK_EQ(r.accepted, 1);
	CHECK_EQ(r.point, 100000);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.submitted, 100000);
	CHECK_EQ(st.completed, 100000);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.entries, 200000);
	CHECK_EQ(counts.nops, 100000);
	CHECK_EQ(counts.releases, 100000);
	nvrm_chan_destroy(ch);
	check_live_stats(cl, &baseline);
	buf_release(cl, &pb);
	final = client_stats(cl);
	CHECK_EQ(final.live_mem, 0);
	CHECK_EQ(final.live_reservations, 0);
	CHECK_EQ(final.live_gpu_maps, 0);
	CHECK_EQ(final.live_cpu_maps, 0);
	CHECK_EQ(final.live_channels, 0);
	CHECK_EQ(final.channels_created, 1);
	teardown(cl);
}

static void check_dead(nvrm_chan *ch, uint32_t error);

static void
test_ticket_timeout(void)
{
	nvrm_gp_entry initial[6], ea[6], eb[1];
	nvrm_submit_opts oa = { .size = sizeof(oa), .timeout_ns = 300000000 };
	nvrm_submit_opts ob = { .size = sizeof(ob), .timeout_ns = 0 };
	nvrm_submit_result r = { .size = sizeof(r) };
	submit_arg a, b;
	pthread_t ta, tb;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 7);
	for (i = 0; i < 6; i++)
		initial[i] = ea[i] = buf_entry(&pb, i, 0);
	eb[0] = buf_entry(&pb, 6, 0);
	nvrm_fake_chan_manual(1);
	nvrm_chan_slice_ns = 1000000ULL;
	CHECK_EQ(nvrm_chan_submit(ch, initial, 6, NULL, &r), NVRM_OK);
	a = (submit_arg){ .ch = ch, .e = ea, .n = 6, .o = &oa };
	b = (submit_arg){ .ch = ch, .e = eb, .n = 1, .o = &ob };
	submit_start(&ta, &a);
	wait_queued(ch, 1);
	submit_start(&tb, &b);
	submit_join(ta, &a);
	submit_join(tb, &b);
	CHECK_EQ(a.rc, NVRM_E_TIMEOUT);
	CHECK_EQ(b.rc, NVRM_E_TIMEOUT);
	CHECK_EQ(a.r.accepted, 0);
	CHECK_EQ(b.r.accepted, 0);
	CHECK_EQ(a.r.point, 0);
	CHECK_EQ(b.r.point, 0);
	CHECK_EQ(queue_len(ch), 0);
	drain(ch, 7);
	CHECK_EQ(nvrm_chan_submit(ch, eb, 1, &ob, &b.r), NVRM_OK);
	CHECK_EQ(b.r.accepted, 1);
	CHECK_EQ(b.r.point, 2);
	drain(ch, 2);
	CHECK_EQ(nvrm_chan_wait(ch, b.r.point, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* Fill the ring of an 8-entry channel; the next 6-element submit must wait. */
static void
queue_fill(nvrm_client *cl, nvrm_chan **ch, test_buf *pb)
{
	nvrm_gp_entry initial[6];
	nvrm_submit_result r = { .size = sizeof(r) };
	unsigned i;

	*ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, pb, 4096), NVRM_OK);
	make_nops(pb, 7);
	for (i = 0; i < 6; i++)
		initial[i] = buf_entry(pb, i, 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(*ch, initial, 6, NULL, &r), NVRM_OK);
}

static void
six_entries(nvrm_gp_entry *e, const test_buf *b)
{
	unsigned i;

	for (i = 0; i < 6; i++)
		e[i] = buf_entry(b, i, 0);
}

/* A queued submit honours its own timeout and does not break the order. */
static void
test_queued_deadline(void)
{
	nvrm_gp_entry ea[6], eb[1], ec[1];
	nvrm_submit_opts ob = { .size = sizeof(ob), .timeout_ns = 50000000 };
	nvrm_chan_status st = { .size = sizeof(st) };
	submit_arg a, b, c;
	pthread_t ta, tb, tc;
	test_buf pb, abuf, cbuf;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t began, va;
	uint32_t dwords;
	unsigned i, seen_a = 0, seen_c = 0, c_after_a = 0;

	setup();
	cl = open_client();
	queue_fill(cl, &ch, &pb);
	CHECK_EQ(buf_init(cl, &abuf, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &cbuf, 4096), NVRM_OK);
	make_nops(&abuf, 6);
	make_nops(&cbuf, 1);
	six_entries(ea, &abuf);
	eb[0] = buf_entry(&pb, 6, 0);
	ec[0] = buf_entry(&cbuf, 0, 0);
	nvrm_chan_slice_ns = 1000000ULL;
	a = (submit_arg){ .ch = ch, .e = ea, .n = 6 };
	submit_start(&ta, &a);
	wait_queued(ch, 1);
	b = (submit_arg){ .ch = ch, .e = eb, .n = 1, .o = &ob };
	began = monotime();
	submit_start(&tb, &b);
	for (i = 0; i < 2000 && b.phase != 2; i++)
		usleep(1000);
	if (b.phase != 2) {
		CHECK(0 && "the queued submit ignored its timeout");
		exit(1);
	}
	submit_join(tb, &b);
	CHECK(monotime() - began < 1000000000ULL);
	CHECK_EQ(b.rc, NVRM_E_TIMEOUT);
	CHECK_EQ(b.r.accepted, 0);
	CHECK_EQ(b.r.point, 0);
	CHECK(strstr(nvrm_client_errmsg(cl), "earlier submits") != NULL);
	CHECK_EQ(queue_len(ch), 1);
	CHECK_EQ(__atomic_load_n(&a.phase, __ATOMIC_ACQUIRE), 1);
	CHECK_EQ(nvrm_fake_chan_step(ch, 7), NVRM_OK);
	submit_join(ta, &a);
	CHECK_EQ(a.rc, NVRM_OK);
	c = (submit_arg){ .ch = ch, .e = ec, .n = 1 };
	submit_start(&tc, &c);
	for (i = 0; i < 400 && (seen_a < 6 || seen_c < 1); i++) {
		CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
		if (st.gp_get != st.gp_put) {
			decode_ring(ch, st.gp_get, &va, &dwords);
			if (va >= abuf.va && va < abuf.va + abuf.bytes)
				seen_a++;
			if (va >= cbuf.va && va < cbuf.va + cbuf.bytes) {
				c_after_a = seen_a == 6;
				seen_c++;
			}
			CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
		}
		usleep(2000);
	}
	submit_join(tc, &c);
	CHECK_EQ(c.rc, NVRM_OK);
	CHECK_EQ(seen_a, 6);
	CHECK_EQ(seen_c, 1);
	CHECK_EQ(c_after_a, 1);
	drain(ch, 9);
	nvrm_chan_destroy(ch);
	buf_release(cl, &cbuf);
	buf_release(cl, &abuf);
	buf_release(cl, &pb);
	teardown(cl);
}
