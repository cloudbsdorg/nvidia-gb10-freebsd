/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_event_cases.h - NVRM_FAKE_FAIL=noevent: the work is done and the
 * semaphore is written, and no event arrives.  Included by chan_test.c, in
 * order; not a file of its own.
 */

enum { EVENT_POLL_MS = 100 };

/* One entry that only waits for the engine to answer: a NOP. */
static int
submit_nop(nvrm_chan *ch, test_buf *pb, nvrm_submit_result *r)
{
	nvrm_gp_entry e;

	put_inc(pb, 0, 0, NVRM_MTHD_NOP, 1);
	put_word(pb, 1, 0);
	e = (nvrm_gp_entry){ .va = pb->va, .dwords = 2 };
	return (nvrm_chan_submit(ch, &e, 1, NULL, r));
}

static void
test_no_completion_event(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_event *ev = NULL;
	nvrm_client *cl;
	nvrm_chan *ch;
	test_buf pb;

	setup();
	cl = open_client();
	CHECK_EQ(nvrm_event_open(cl, &ev), NVRM_OK);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	/* with the event the release of the semaphore wakes the descriptor */
	CHECK_EQ(submit_nop(ch, &pb, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, EVENT_POLL_MS), 1);
	CHECK_EQ(nvrm_event_drain(ev) >= 0, 1);
	/* noevent: the work is done, the wait ends, nothing woke */
	setenv("NVRM_FAKE_FAIL", "noevent", 1);
	CHECK_EQ(submit_nop(ch, &pb, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_event_poll(ev, EVENT_POLL_MS), 0);
	unsetenv("NVRM_FAKE_FAIL");
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	nvrm_event_close(ev);
	teardown(cl);
}
