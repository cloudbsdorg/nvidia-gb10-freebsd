/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_quiesce_cases.h - 5 test cases: quiesce_refused_at_close, deferred_release_missing_records, deferred_release, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

/* A refused destroy whose channel the device refuses to stop at the close:
 * the ring memory stays mapped and readable until the backend client closes,
 * and is gone then. */
static void
test_quiesce_refused_at_close(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_mem_ops mo = nvrm_fake_mem_ops;
	nvrm_fake_mem_stats bs;
	nvrm_fake_mem_test_stats ts;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t leaked;

	setup();
	nvrm_fake_mem_test_stats_get(&ts);
	leaked = ts.leaked_objects;
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	/* A buffer after the channel: the channel's memory and its
	 * reservation are not the first of their lists. */
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	close_client = cl;
	close_ring_va = ch->ring_va;
	mo.client_close = watch_client_close;
	cl->mops = &mo;
	destroy_fails = 1;
	nvrm_chan_destroy(ch);
	destroy_fails = 0;
	nvrm_fake_chan_quiesce_fail(1);
	nvrm_client_close(cl);
	nvrm_fake_chan_quiesce_fail(0);
	CHECK_EQ(quiesce_calls, 1);
	CHECK_EQ(forget_calls, 1);
	/* Both refusals are counted. */
	CHECK_EQ(close_failed, 2);
	/* The ring was still there when the backend client closed: the
	 * device may still use it. */
	CHECK_EQ(close_objects, 1);
	CHECK_EQ(close_reservations, 1);
	CHECK_EQ(close_maps, 2);
	CHECK_EQ(close_ring_readable, 1);
	/* And it is gone now. */
	CHECK_EQ(close_objects_after, 0);
	CHECK_EQ(close_reservations_after, 0);
	CHECK_EQ(close_maps_after, 0);
	nvrm_fake_mem_stats_get(&bs);
	CHECK_EQ(bs.objects, 0);
	CHECK_EQ(bs.reservations, 0);
	teardown(NULL);
	nvrm_fake_mem_test_stats_get(&ts);
	CHECK_EQ(ts.leaked_objects, leaked);
}

/*
 * The deferral looks for the ring's memory and its reservation on the
 * client's lists.  A list that does not have them (the lists are the
 * client's own and a caller may not touch them, but the walk must not run
 * off the end of a list when it does) ends the walk: nothing is unlinked
 * that is not there, and the close goes on.  The first round has no memory
 * on the list, the second has no reservation.
 */
static void
test_deferred_release_missing_records(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_mem_ops mo = nvrm_fake_mem_ops;
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_mem **mp;
	nvrm_reserve **rp;
	int round;

	for (round = 0; round < 2; round++) {
		setup();
		cl = open_client();
		swap_destroy_ops(cl, &be, &co, &saved);
		cl->mops = &mo;
		ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
		if (round == 0) {
			for (mp = &cl->mems; *mp != ch->mem; mp = &(*mp)->next)
				;
			*mp = ch->mem->next;
		} else {
			for (rp = &cl->reserves; (*rp)->va != ch->ring_va;
			    rp = &(*rp)->next)
				;
			*rp = (*rp)->next;
		}
		destroy_fails = 1;
		nvrm_chan_destroy(ch);
		destroy_fails = 0;
		nvrm_fake_chan_quiesce_fail(1);
		nvrm_client_close(cl);
		nvrm_fake_chan_quiesce_fail(0);
		CHECK_EQ(forget_calls, 1);
		teardown(NULL);
	}
}

/*
 * The release of a channel the device refused to stop is deferred to the
 * close of the backend client: no memory or VA call may reach the backend
 * before that close, the ring stays readable through the fake GPU until
 * then, and the backend records are forgotten after it.  The counters end
 * where they must.
 */
static void
test_deferred_release(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_mem_ops mo = counting_mem_ops();
	nvrm_fake_mem_stats bs;
	nvrm_fake_mem_test_stats ts;
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_reserve *r;
	uint64_t leaked;

	setup();
	nvrm_fake_mem_test_stats_get(&ts);
	leaked = ts.leaked_objects;
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	mo.client_close = watch_client_close;
	cl->mops = &mo;
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	/* The records of the ring: its memory object and its reservation. */
	watch_bmem = ch->mem->b;
	watch_client = cl;
	for (r = cl->reserves; r->va != ch->ring_va; r = r->next)
		;
	watch_bres = r->b;
	close_client = cl;
	close_ring_va = ch->ring_va;
	destroy_fails = 1;
	nvrm_chan_destroy(ch);
	destroy_fails = 0;
	nvrm_fake_chan_quiesce_fail(1);
	nvrm_client_close(cl);
	nvrm_fake_chan_quiesce_fail(0);
	/* No memory or VA call reached the backend before it closed. */
	CHECK_EQ(close_mem_free, 0);
	CHECK_EQ(close_unmap_gpu, 0);
	CHECK_EQ(close_unmap_cpu, 0);
	CHECK_EQ(close_va_release, 0);
	/* The ring was still readable then: the device may still use it. */
	CHECK_EQ(close_ring_readable, 1);
	/* The backend records were forgotten after the client closed. */
	CHECK_EQ(count_mem_forget, 1);
	CHECK_EQ(count_res_forget, 1);
	/* And the counters of the client end where they must. */
	CHECK_EQ(watch_stats.live_mem, 0);
	CHECK_EQ(watch_stats.live_bytes, 0);
	CHECK_EQ(watch_stats.live_reservations, 0);
	CHECK_EQ(watch_stats.live_gpu_maps, 0);
	CHECK_EQ(watch_stats.live_cpu_maps, 0);
	CHECK_EQ(watch_stats.live_channels, 0);
	/* Nothing leaked. */
	nvrm_fake_mem_stats_get(&bs);
	CHECK_EQ(bs.objects, 0);
	CHECK_EQ(bs.reservations, 0);
	teardown(NULL);
	nvrm_fake_mem_test_stats_get(&ts);
	CHECK_EQ(ts.leaked_objects, leaked);
}

/* Submit n entries with a zero timeout: a ring without room returns
 * NVRM_E_TIMEOUT with the accepted count in r. */
static int
submit_now(nvrm_chan *ch, const nvrm_gp_entry *e, unsigned n,
    nvrm_submit_result *r)
{
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = 0 };

	r->size = sizeof(*r);
	return (nvrm_chan_submit(ch, e, n, &o, r));
}

static void
read_segment(const nvrm_chan *ch, unsigned slot, uint32_t *words)
{
	memcpy(words, (const char *)ch->cpu +
	    NVRM_CHAN_SEG_OFF(ch->entries, slot), NVRM_CHAN_SEG_BYTES);
}

/* The get offset of a class that has none: it never moves (see nvrm_chan(3)). */
static uint32_t
stuck_gp_get(nvrm_bchan *b)
{
	(void)b;
	return (0);
}

/*
 * The ring wraps when the RM publishes no get offset.  The room is counted
 * with the progress semaphore alone, so the submits keep going round the
 * ring: with the get offset counted as well, the core waits for a get that
 * never moves and the submit runs into its deadline.
 */
static void
test_ring_wrap_without_get(void)
{
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	const nvrm_backend_ops *saved;
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = 100000000ULL };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_gp_entry e[2];
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i;

	setup();
	cl = open_client();
	saved = cl->ops;
	co = nvrm_fake_chan_ops;
	co.gp_get = stuck_gp_get;
	be = *saved;
	be.chan = &co;
	cl->ops = &be;
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 2);
	e[0] = buf_entry(&pb, 0, 0);
	e[1] = buf_entry(&pb, 1, 0);
	/* ten times round the ring of eight entries: every submit must find
	 * the room its batch needs */
	for (i = 0; i < 40; i++) {
		CHECK_EQ(nvrm_chan_submit(ch, e, 1, &o, &r), NVRM_OK);
		CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	}
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_get, 0);
	CHECK_EQ(st.gp_put, 80 & 7);
	CHECK_EQ(st.submitted, 40);
	CHECK_EQ(st.completed, 40);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	cl->ops = saved;
	teardown(cl);
}

/*
 * The room of a ring is counted from the slots whose batch has run, with no
 * get offset to help: batches are put in without a wait, so the slots stay
 * held until the engine runs them.  The count is the free run from GP_PUT
 * less the release, and it follows the put round the ring.
 */
static void
test_fill_without_wait_no_get(void)
{
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	const nvrm_backend_ops *saved;
	nvrm_gp_entry e[3];
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	uint32_t before[NVRM_RELEASE_SEG_DWORDS], after[NVRM_RELEASE_SEG_DWORDS];
	static const unsigned want[] = { 6, 4, 2, 0 };
	unsigned i, space = 99;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	saved = cl->ops;
	co = nvrm_fake_chan_ops;
	co.gp_get = stuck_gp_get;
	be = *saved;
	be.chan = &co;
	cl->ops = &be;
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 3);
	for (i = 0; i < 3; i++)
		e[i] = buf_entry(&pb, i, 0);
	nvrm_fake_chan_manual(1);
	nvrm_fake_chan_lag(1);
	/* every batch is two slots: the room falls 6, 4, 2, 0 (one slot of
	 * the ring always stays empty) */
	for (i = 0; i < 4; i++) {
		CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
		CHECK_EQ(space, want[i]);
		if (i < 3)
			CHECK_EQ(submit_now(ch, e, 1, &r), NVRM_OK);
	}
	/* the engine has run nothing: the get offset reads 0 and the ring
	 * holds three batches (six of the eight slots).  A batch of one
	 * element would take the last two slots and put GP_PUT on slot 0, the
	 * slot the GPU fetches next, which reads as an empty ring: nothing is
	 * placed, and the release of the first batch stays as it was */
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_get, 0);
	CHECK_EQ(st.completed, 0);
	read_segment(ch, 1, before);
	CHECK_EQ(submit_now(ch, e, 3, &r), NVRM_E_TIMEOUT);
	CHECK_EQ(r.accepted, 0);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.gp_put, 6);
	read_segment(ch, 1, after);
	CHECK(memcmp(before, after, sizeof(before)) == 0);
	/* the engine runs it all: the room is back in full */
	drain(ch, 16);
	CHECK_EQ(nvrm_chan_wait(ch, 3, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
	CHECK_EQ(space, 6);
	/* a batch over the end of the ring: the room follows the put round */
	CHECK_EQ(submit_now(ch, e, 1, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
	CHECK_EQ(space, 4);
	drain(ch, 16);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	cl->ops = saved;
	teardown(cl);
}
