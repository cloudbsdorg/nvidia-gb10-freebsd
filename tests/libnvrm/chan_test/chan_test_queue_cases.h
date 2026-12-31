/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_queue_cases.h - 6 test cases: queue_handoff, queue_death, wait_concurrency, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

/* The next submitter takes over when the head leaves, even with a ten-second
 * slice: two elements wait for space, and the one behind them then fits. */
static void
test_queue_handoff(void)
{
	nvrm_gp_entry ea[2], eb[1];
	submit_arg a, b;
	pthread_t ta, tb;
	test_buf pb, abuf;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t elapsed;

	setup();
	cl = open_client();
	queue_fill(cl, &ch, &pb);
	CHECK_EQ(buf_init(cl, &abuf, 4096), NVRM_OK);
	make_nops(&abuf, 2);
	nvrm_chan_slice_ns = 10000000000ULL;
	ea[0] = buf_entry(&abuf, 0, 0);
	ea[1] = buf_entry(&abuf, 1, 0);
	eb[0] = buf_entry(&pb, 6, 0);
	a = (submit_arg){ .ch = ch, .e = ea, .n = 2 };
	b = (submit_arg){ .ch = ch, .e = eb, .n = 1 };
	submit_start(&ta, &a);
	wait_queued(ch, 1);
	usleep(20000);
	submit_start(&tb, &b);
	wait_queued(ch, 2);
	usleep(20000);
	elapsed = step_and_wait(ch, 7, 4000, &b);
	if (b.phase != 2) {
		CHECK(0 && "the queued submit did not take its turn");
		exit(1);
	}
	submit_join(ta, &a);
	submit_join(tb, &b);
	CHECK_EQ(a.rc, NVRM_OK);
	CHECK_EQ(b.rc, NVRM_OK);
	CHECK(elapsed < 2000000000ULL);
	drain(ch, 9);
	nvrm_chan_destroy(ch);
	buf_release(cl, &abuf);
	buf_release(cl, &pb);
	teardown(cl);
}

/* A channel that dies releases the head and every queued submitter. */
static void
test_queue_death(void)
{
	nvrm_gp_entry ea[6], eb[1];
	submit_arg a, b;
	pthread_t ta, tb;
	test_buf pb, abuf;
	nvrm_client *cl;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	queue_fill(cl, &ch, &pb);
	CHECK_EQ(buf_init(cl, &abuf, 4096), NVRM_OK);
	make_nops(&abuf, 6);
	six_entries(ea, &abuf);
	eb[0] = buf_entry(&pb, 6, 0);
	nvrm_chan_slice_ns = 10000000000ULL;
	a = (submit_arg){ .ch = ch, .e = ea, .n = 6 };
	b = (submit_arg){ .ch = ch, .e = eb, .n = 1 };
	submit_start(&ta, &a);
	wait_queued(ch, 1);
	usleep(20000);
	submit_start(&tb, &b);
	wait_queued(ch, 2);
	usleep(20000);
	nvrm_fake_chan_fault(ch, 77);
	submit_join(ta, &a);
	submit_join(tb, &b);
	CHECK_EQ(a.rc, NVRM_E_LOST);
	CHECK_EQ(b.rc, NVRM_E_LOST);
	CHECK_EQ(queue_len(ch), 0);
	check_dead(ch, 77);
	nvrm_chan_destroy(ch);
	buf_release(cl, &abuf);
	buf_release(cl, &pb);
	teardown(cl);
}

static void
test_wait_concurrency(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e;
	fake_action action;
	pthread_t tid;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t began, elapsed;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 1);
	e = buf_entry(&pb, 0, 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	action = (fake_action){ .ch = ch, .entries = 2 };
	CHECK_EQ(pthread_create(&tid, NULL, fake_action_thread, &action), 0);
	nvrm_chan_slice_ns = 10000000000ULL + 999999999ULL;
	began = monotime();
	CHECK_EQ(nvrm_chan_wait(ch, r.point, UINT64_MAX), NVRM_OK);
	elapsed = monotime() - began;
	CHECK_EQ(pthread_join(tid, NULL), 0);
	CHECK_EQ(action.rc, NVRM_OK);
	CHECK(elapsed < 2000000000ULL);

	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	nvrm_chan_slice_ns = 1000000ULL;
	began = monotime();
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 20000000), NVRM_E_TIMEOUT);
	elapsed = monotime() - began;
	CHECK(elapsed >= 1000000ULL && elapsed < 2000000000ULL);
	action = (fake_action){ .ch = ch, .fault_code = 91 };
	CHECK_EQ(pthread_create(&tid, NULL, fake_action_thread, &action), 0);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, UINT64_MAX), NVRM_E_LOST);
	CHECK_EQ(pthread_join(tid, NULL), 0);
	CHECK_EQ(action.rc, NVRM_OK);
	check_dead(ch, 91);
	CHECK_EQ(nvrm_chan_wait(ch, 1, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

static void
test_auto_rescan(void)
{
	nvrm_gp_entry ea, eb;
	nvrm_submit_result ra = { .size = sizeof(ra) };
	nvrm_submit_result rb = { .size = sizeof(rb) };
	nvrm_fake_chan_counts_t counts;
	test_buf pba, pbb, sem;
	nvrm_client *cl;
	nvrm_chan *a, *b;
	uint32_t value;

	setup();
	cl = open_client();
	a = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	b = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pba, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &pbb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &sem, 4096), NVRM_OK);
	*(uint32_t *)sem.cpu = 2;
	(void)put_sem_frame(&pbb, 0, sem.va, 2, NVRM_SEM_ACQ_CIRC_GEQ);
	put_inc(&pbb, 6, 0, NVRM_MTHD_SEM_ADDR_LO, 4);
	put_word(&pbb, 7, (uint32_t)sem.va & 0xfffffffcU);
	put_word(&pbb, 8, (uint32_t)(sem.va >> 32));
	put_word(&pbb, 9, 3);
	put_word(&pbb, 10, 0);
	put_word(&pbb, 11, nvrm_method_immd(0, NVRM_MTHD_SEM_EXECUTE,
	    NVRM_SEM_ACQ_CIRC_GEQ));
	(void)put_sem_frame(&pba, 0, sem.va, 3, NVRM_SEM_RELEASE);
	eb = (nvrm_gp_entry){ .va = pbb.va, .dwords = 12 };
	ea = (nvrm_gp_entry){ .va = pba.va, .dwords = 6 };

	CHECK_EQ(nvrm_chan_submit(b, &eb, 1, NULL, &rb), NVRM_OK);
	counts = nvrm_fake_chan_counts(b);
	CHECK_EQ(counts.entries, 0);
	CHECK_EQ(counts.acquires, 2);
	CHECK_EQ(nvrm_chan_wait(b, rb.point, 0), NVRM_E_TIMEOUT);
	CHECK_EQ(nvrm_chan_submit(a, &ea, 1, NULL, &ra), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(a, ra.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(b, rb.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(sem.mem, 0, &value, sizeof(value)), NVRM_OK);
	CHECK_EQ(value, 3);
	counts = nvrm_fake_chan_counts(b);
	CHECK_EQ(counts.entries, 2);
	CHECK_EQ(counts.acquires, 4); /* one retry before A's release, one after */
	counts = nvrm_fake_chan_counts(a);
	CHECK_EQ(counts.entries, 2);
	CHECK_EQ(counts.releases, 2);
	nvrm_chan_destroy(b);
	nvrm_chan_destroy(a);
	buf_release(cl, &sem);
	buf_release(cl, &pbb);
	buf_release(cl, &pba);
	teardown(cl);
}

static void
expect_words_fault(nvrm_client *cl, uint32_t engines, const uint32_t *words,
    unsigned nwords, uint32_t error)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e;
	test_buf pb;
	nvrm_chan *ch;

	ch = make_chan(cl, engines, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	memcpy(pb.cpu, words, nwords * sizeof(*words));
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = nwords };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	check_dead(ch, error);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
}

static void
test_method_faults(void)
{
	uint32_t storage[11];
	test_buf words = { .cpu = storage };
	nvrm_client *cl;
	uint32_t word;

	setup();
	cl = open_client();
	nvrm_fake_chan_manual(1);
	word = nvrm_method_header(0, NVRM_MTHD_NOP, 0, 0);
	expect_words_fault(cl, NVRM_ENG_COMPUTE, &word, 1,
	    NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	word = nvrm_method_header(0, NVRM_MTHD_NOP, 1, NVRM_MTHD_OP_INC);
	expect_words_fault(cl, NVRM_ENG_COMPUTE, &word, 1,
	    NVRM_FAKE_CHAN_ERR_UNSUPPORTED);

	(void)put_sem_frame(&words, 0, 0x1000, 1,
	    NVRM_SEM_RELEASE | NVRM_SEM_PAYLOAD_64);
	expect_words_fault(cl, NVRM_ENG_COMPUTE, storage, 6,
	    NVRM_FAKE_CHAN_ERR_MMU);
	(void)put_sem_frame(&words, 0, 0x1000, 1,
	    NVRM_SEM_ACQUIRE | NVRM_SEM_PAYLOAD_64);
	expect_words_fault(cl, NVRM_ENG_COMPUTE, storage, 6,
	    NVRM_FAKE_CHAN_ERR_MMU);
	(void)put_sem_frame(&words, 0, 0x1000, 1, NVRM_SEM_ACQUIRE);
	expect_words_fault(cl, NVRM_ENG_COMPUTE, storage, 6,
	    NVRM_FAKE_CHAN_ERR_MMU);
	(void)put_sem_frame(&words, 0, 0x1000, 1,
	    NVRM_SEM_ACQ_CIRC_GEQ | NVRM_SEM_PAYLOAD_64);
	expect_words_fault(cl, NVRM_ENG_COMPUTE, storage, 6,
	    NVRM_FAKE_CHAN_ERR_MMU);

	(void)put_copy_frame(&words, 0, &(copy_frame){
	    .launch = LAUNCH_PIPELINED_PITCH | NVRM_FAKE_COPY_LAUNCH_SEMAPHORE });
	expect_words_fault(cl, NVRM_ENG_COPY, storage, 11,
	    NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	(void)put_copy_frame(&words, 0, &(copy_frame){
	    .launch = NVRM_FAKE_COPY_TYPE_PIPELINED });
	expect_words_fault(cl, NVRM_ENG_COPY, storage, 11,
	    NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	(void)put_copy_frame(&words, 0, &(copy_frame){
	    .launch = NVRM_FAKE_COPY_TYPE_INVALID | LAUNCH_PITCH });
	expect_words_fault(cl, NVRM_ENG_COPY, storage, 11,
	    NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	(void)put_copy_frame(&words, 0, &(copy_frame){ .in = 0x1000,
	    .pitch_in = 64, .pitch_out = 64, .length = 64, .lines = 1,
	    .launch = LAUNCH_PIPELINED_PITCH });
	expect_words_fault(cl, NVRM_ENG_COPY, storage, 11,
	    NVRM_FAKE_CHAN_ERR_MMU);
	teardown(cl);
}

/* The copy class has to be bound on its subchannel before the first method
 * of the subchannel: a channel straight from nvrm_chan_create has nothing
 * bound, and a copy method on it kills the channel; after SET_OBJECT with the
 * granted class the same copy runs.  (The UVM driver pushes SET_OBJECT first on
 * every copy channel of every generation; NVK leaves the copy class to its
 * kernel; the RM does not bind it for the caller.) */
static void
test_copy_needs_bind(void)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_chan_counts_t counts;
	nvrm_gp_entry e;
	test_buf pb, src, dst;
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { .engines = NVRM_ENG_COPY, .entries = 8 };

	setup();
	cl = open_client();
	nvrm_fake_chan_manual(1);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	memset(src.cpu, 0x5a, 64);
	/* no bind: refused, nothing copied */
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	(void)put_copy_frame(&pb, 0, &(copy_frame){ .in = src.va,
	    .out = dst.va, .pitch_in = 64, .pitch_out = 64, .length = 64,
	    .lines = 1, .launch = LAUNCH_PIPELINED_PITCH });
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = 11 };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	check_dead(ch, NVRM_FAKE_CHAN_ERR_UNSUPPORTED);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.copies, 0);
	nvrm_chan_destroy(ch);
	/* bound first: the same frame runs */
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	e = put_bound_copy(&pb, NVRM_FAKE_CLASS_COPY, &src, &dst);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.copies, 1);
	CHECK_EQ(counts.bytes_copied, 64);
	nvrm_chan_destroy(ch);
	buf_release(cl, &dst);
	buf_release(cl, &src);
	buf_release(cl, &pb);
	teardown(cl);
}

static void
test_method_matrix(void)
{
	nvrm_gp_entry e;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_fake_chan_counts_t counts;
	nvrm_chan_info info = { .size = sizeof(info) };
	test_buf pb, copy_pb;
	nvrm_client *cl;
	nvrm_chan *ch, *copy;
	unsigned pos;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	copy = make_chan(cl, NVRM_ENG_COPY, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &copy_pb, 4096), NVRM_OK);
	/* a method of a subchannel with no object bound is refused: the compute
	 * class is bound first; the host methods (below 0x100) and the methods
	 * the engine does not model are ignored, counted and not refused */
	put_inc(&pb, 0, 1, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, 1, NVRM_FAKE_CLASS_COMPUTE);
	put_word(&pb, 2, nvrm_method_immd(0, NVRM_MTHD_WFI, 0));
	put_word(&pb, 3, nvrm_method_immd(0, 0x7c, 0));
	put_word(&pb, 4, nvrm_method_immd(1, 0x400, 0));
	put_word(&pb, 5, nvrm_method_immd(1, 0x404, 0));
	put_inc(&pb, 6, 0, NVRM_MTHD_NOP, 2);
	((uint32_t *)pb.cpu)[6] = nvrm_method_header(0, NVRM_MTHD_NOP, 2,
	    NVRM_MTHD_OP_NON_INC);
	put_word(&pb, 7, 0x11);
	put_word(&pb, 8, 0x22);
	((uint32_t *)pb.cpu)[9] = nvrm_method_header(0, NVRM_MTHD_NOP, 2,
	    NVRM_MTHD_OP_ONE_INC);
	put_word(&pb, 10, 0x33);
	put_word(&pb, 11, 0x44);
	pos = put_sem_frame(&pb, 12, 0, 0, 2);
	CHECK_EQ(pos, 18);
	/* SET_OBJECT accepts the class granted on its subchannel. */
	put_inc(&pb, pos, 1, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, pos + 1, NVRM_FAKE_CLASS_COMPUTE);
	pos += 2;
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = pos };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.subch_class[1], NVRM_FAKE_CLASS_COMPUTE);
	CHECK_EQ(info.subch_class[2], 0);
	counts = nvrm_fake_chan_counts(ch);
	CHECK_EQ(counts.entries, 2);
	CHECK_EQ(counts.methods, 20);
	CHECK_EQ(counts.nops, 3);
	CHECK_EQ(counts.ignored, 5);
	CHECK_EQ(counts.releases, 1);

	put_word(&copy_pb, 0, nvrm_method_immd(4, 0x500, 0));
	pos = put_copy_frame(&copy_pb, 1, &(copy_frame){ .length = 4096,
	    .lines = 4, .launch = LAUNCH_PITCH });
	e = (nvrm_gp_entry){ .va = copy_pb.va, .dwords = pos };
	CHECK_EQ(nvrm_chan_submit(copy, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(copy, r.point, 0), NVRM_OK);
	counts = nvrm_fake_chan_counts(copy);
	CHECK_EQ(counts.copies, 1);
	CHECK_EQ(counts.bytes_copied, 0);
	CHECK_EQ(counts.ignored, 1);
	CHECK_EQ(counts.entries, 2);
	nvrm_chan_destroy(copy);
	nvrm_chan_destroy(ch);
	buf_release(cl, &copy_pb);
	buf_release(cl, &pb);
	teardown(cl);
}
