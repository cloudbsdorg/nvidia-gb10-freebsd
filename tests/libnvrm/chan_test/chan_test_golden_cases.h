/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_golden_cases.h - 6 test cases: golden_words, no_kick_space, lost_wakeup, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

static uint32_t
gold_header(unsigned subch, unsigned method, unsigned count, unsigned op)
{
	switch (op) {
	case NVRM_MTHD_OP_INC:
		return (DRF_NUM(906F, _DMA_INCR, _ADDRESS, method >> 2) |
		    DRF_NUM(906F, _DMA_INCR, _SUBCHANNEL, subch) |
		    DRF_NUM(906F, _DMA_INCR, _COUNT, count) |
		    DRF_DEF(906F, _DMA_INCR, _OPCODE, _VALUE));
	case NVRM_MTHD_OP_NON_INC:
		return (DRF_NUM(906F, _DMA_NONINCR, _ADDRESS, method >> 2) |
		    DRF_NUM(906F, _DMA_NONINCR, _SUBCHANNEL, subch) |
		    DRF_NUM(906F, _DMA_NONINCR, _COUNT, count) |
		    DRF_DEF(906F, _DMA_NONINCR, _OPCODE, _VALUE));
	case NVRM_MTHD_OP_ONE_INC:
		return (DRF_NUM(906F, _DMA_ONEINCR, _ADDRESS, method >> 2) |
		    DRF_NUM(906F, _DMA_ONEINCR, _SUBCHANNEL, subch) |
		    DRF_NUM(906F, _DMA_ONEINCR, _COUNT, count) |
		    DRF_DEF(906F, _DMA_ONEINCR, _OPCODE, _VALUE));
	default:
		return (DRF_NUM(906F, _DMA_IMMD, _ADDRESS, method >> 2) |
		    DRF_NUM(906F, _DMA_IMMD, _SUBCHANNEL, subch) |
		    DRF_NUM(906F, _DMA_IMMD, _DATA, count) |
		    DRF_DEF(906F, _DMA_IMMD, _OPCODE, _VALUE));
	}
}

static void
check_header_words(void)
{
	static const unsigned ops[] = { NVRM_MTHD_OP_INC, NVRM_MTHD_OP_NON_INC,
	    NVRM_MTHD_OP_IMMD, NVRM_MTHD_OP_ONE_INC };
	uint32_t hdr;
	unsigned i;

	for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
		hdr = nvrm_method_header(5, NVRM_MTHD_SEM_EXECUTE, 0x123,
		    ops[i]);
		CHECK_EQ(hdr, gold_header(5, NVRM_MTHD_SEM_EXECUTE, 0x123,
		    ops[i]));
		CHECK_EQ(nvrm_method_op(hdr), ops[i]);
		CHECK_EQ(nvrm_method_subch(hdr), 5);
		CHECK_EQ(nvrm_method_address(hdr), NVRM_MTHD_SEM_EXECUTE);
		CHECK_EQ(nvrm_method_count(hdr), 0x123);
	}
	CHECK_EQ(nvrm_method_immd(3, NVRM_MTHD_WFI, 0x1abc),
	    gold_header(3, NVRM_MTHD_WFI, 0x1abc, NVRM_MTHD_OP_IMMD));
}

static void
check_method_numbers(void)
{
	CHECK_EQ(NVRM_MTHD_SET_OBJECT, NVC86F_SET_OBJECT);
	CHECK_EQ(NVRM_MTHD_NOP, NV906F_NOP);
	CHECK_EQ(NVRM_MTHD_SEM_ADDR_LO, NVC86F_SEM_ADDR_LO);
	CHECK_EQ(NVRM_MTHD_SEM_ADDR_HI, NVC86F_SEM_ADDR_HI);
	CHECK_EQ(NVRM_MTHD_SEM_PAYLOAD_LO, NVC86F_SEM_PAYLOAD_LO);
	CHECK_EQ(NVRM_MTHD_SEM_PAYLOAD_HI, NVC86F_SEM_PAYLOAD_HI);
	CHECK_EQ(NVRM_MTHD_SEM_EXECUTE, NVC86F_SEM_EXECUTE);
	CHECK_EQ(NVRM_MTHD_WFI, NVC86F_WFI);
	CHECK_EQ(NVRM_SEM_ACQUIRE, DRF_DEF(C86F, _SEM_EXECUTE, _OPERATION,
	    _ACQUIRE));
	CHECK_EQ(NVRM_SEM_RELEASE, DRF_DEF(C86F, _SEM_EXECUTE, _OPERATION,
	    _RELEASE));
	CHECK_EQ(NVRM_SEM_ACQ_CIRC_GEQ, DRF_DEF(C86F, _SEM_EXECUTE,
	    _OPERATION, _ACQ_CIRC_GEQ));
	CHECK_EQ(NVRM_SEM_WFI, DRF_NUM(C86F, _SEM_EXECUTE, _RELEASE_WFI, 1));
	CHECK_EQ(NVRM_SEM_PAYLOAD_64, DRF_NUM(C86F, _SEM_EXECUTE,
	    _PAYLOAD_SIZE, 1));
}

/* The words of the host release and of a GP entry, built from the class
 * headers' own field macros: SEM_ADDR_LO holds va >> 2 in bits 31:2. */
static void
test_golden_words(void)
{
	const uint64_t sem_va = 0x12cdef1234ULL, point = 0x1122334455667788ULL;
	uint32_t seg[NVRM_RELEASE_SEG_DWORDS];
	uint32_t e0, e1;
	unsigned n, i;

	check_header_words();
	check_method_numbers();
	memset(seg, 0xee, sizeof(seg));
	n = nvrm_release_segment(seg, sem_va, point);
	CHECK_EQ(n, NVRM_RELEASE_DWORDS);
	CHECK_EQ(seg[0], gold_header(0, NVC86F_SEM_ADDR_LO, 5,
	    NVRM_MTHD_OP_INC));
	CHECK_EQ(seg[1], DRF_NUM(C86F, _SEM_ADDR_LO, _OFFSET,
	    (uint32_t)(sem_va >> 2)));
	CHECK_EQ(seg[1], 0xcdef1234);
	CHECK_EQ(seg[2], DRF_NUM(C86F, _SEM_ADDR_HI, _OFFSET,
	    (uint32_t)(sem_va >> 32)));
	CHECK_EQ(seg[3], 0x55667788);
	CHECK_EQ(seg[4], 0x11223344);
	CHECK_EQ(seg[5], DRF_DEF(C86F, _SEM_EXECUTE, _OPERATION, _RELEASE) |
	    DRF_NUM(C86F, _SEM_EXECUTE, _RELEASE_WFI, 1) |
	    DRF_NUM(C86F, _SEM_EXECUTE, _PAYLOAD_SIZE, 1));
	for (i = n; i < NVRM_RELEASE_SEG_DWORDS; i++)
		CHECK_EQ(seg[i], 0);

	e0 = nvrm_gp_entry0(sem_va);
	e1 = nvrm_gp_entry1(sem_va, 0x1234, 0);
	CHECK_EQ(e0, DRF_DEF(C86F, _GP_ENTRY0, _FETCH, _UNCONDITIONAL) |
	    DRF_NUM(C86F, _GP_ENTRY0, _GET, (uint32_t)(sem_va >> 2)));
	CHECK_EQ(e1, DRF_NUM(C86F, _GP_ENTRY1, _GET_HI,
	    (uint32_t)(sem_va >> 32)) | DRF_NUM(C86F, _GP_ENTRY1, _LENGTH,
	    0x1234) | DRF_DEF(C86F, _GP_ENTRY1, _SYNC, _PROCEED));
	CHECK_EQ(nvrm_gp_decode_va(e0, e1), sem_va);
	CHECK_EQ(nvrm_gp_decode_dwords(e1), 0x1234);
	CHECK_EQ(nvrm_gp_decode_no_prefetch(e1), 0);
	e1 = nvrm_gp_entry1(sem_va, 0x1234, 1);
	CHECK_EQ(e1, DRF_NUM(C86F, _GP_ENTRY1, _GET_HI,
	    (uint32_t)(sem_va >> 32)) | DRF_NUM(C86F, _GP_ENTRY1, _LENGTH,
	    0x1234) | DRF_DEF(C86F, _GP_ENTRY1, _SYNC, _WAIT));
	CHECK_EQ(nvrm_gp_decode_no_prefetch(e1), 1);
}

/* A NO_KICK submit that must wait for ring space rings the doorbell first:
 * in auto mode nothing else would ever drain the ring. */
static void
test_no_kick_space(void)
{
	nvrm_gp_entry e[12];
	nvrm_submit_opts o = { .size = sizeof(o), .flags = NVRM_SUBMIT_NO_KICK,
	    .timeout_ns = 1000000000ULL };
	nvrm_submit_opts ob = { .size = sizeof(ob), .timeout_ns = 1000000000ULL };
	nvrm_submit_result r = { .size = sizeof(r) };
	submit_arg a, b;
	pthread_t ta, tb;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;

	ch = setup_nops(&cl, &pb, 12, e);
	CHECK_EQ(nvrm_chan_submit(ch, e, 12, &o, &r), NVRM_OK);
	CHECK_EQ(r.accepted, 12);
	CHECK_EQ(r.point, 2);
	CHECK_EQ(nvrm_chan_kick(ch), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);

	/* a head that finds the ring held by unkicked work kicks it too */
	a = (submit_arg){ .ch = ch, .e = e, .n = 6, .o = &o };
	submit_start(&ta, &a);
	submit_join(ta, &a);
	CHECK_EQ(a.rc, NVRM_OK);
	CHECK_EQ(a.r.accepted, 6);
	b = (submit_arg){ .ch = ch, .e = e + 6, .n = 1, .o = &ob };
	submit_start(&tb, &b);
	submit_join(tb, &b);
	CHECK_EQ(b.rc, NVRM_OK);
	CHECK_EQ(b.r.accepted, 1);
	CHECK_EQ(nvrm_chan_wait(ch, b.r.point, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

static nvrm_chan *hook_chan;
static unsigned hook_calls;
static unsigned hook_steps = 2;

/* Runs between the unlock and the sleep: the fake makes progress there. */
static void
step_in_hook(void)
{
	hook_calls++;
	nvrm_chan_presleep_hook = NULL;
	(void)nvrm_fake_chan_step(hook_chan, hook_steps);
}

/* Progress between the check and the sleep is not lost, even with a slice
 * ten times longer than the test allows. */
static void
test_lost_wakeup(void)
{
	nvrm_gp_entry e[7];
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = 3000000000ULL };
	nvrm_submit_result r = { .size = sizeof(r) };
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t began;

	ch = setup_nops(&cl, &pb, 7, e);
	nvrm_fake_chan_manual(1);
	nvrm_chan_slice_ns = 10000000000ULL;
	CHECK_EQ(nvrm_chan_submit(ch, e, 6, NULL, &r), NVRM_OK);
	hook_chan = ch;
	hook_calls = 0;
	/* the room for the next entry comes when the release of the batch that
	 * holds the ring has run: the seven entries of that batch */
	hook_steps = 7;
	nvrm_chan_presleep_hook = step_in_hook;
	began = monotime();
	CHECK_EQ(nvrm_chan_submit(ch, e + 6, 1, &o, &r), NVRM_OK);
	CHECK(monotime() - began < 1000000000ULL);
	CHECK_EQ(hook_calls, 1);
	CHECK_EQ(r.accepted, 1);

	/* the same for a wait: the element and its release run in the hook */
	drain(ch, 8);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_OK);
	hook_calls = 0;
	hook_steps = 2;
	nvrm_chan_presleep_hook = step_in_hook;
	began = monotime();
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 3000000000ULL), NVRM_OK);
	CHECK(monotime() - began < 1000000000ULL);
	CHECK_EQ(hook_calls, 1);
	drain(ch, 8);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* With a finite deadline a sleep never runs past it, whatever the slice. */
static void
test_deadline_sleep(void)
{
	nvrm_gp_entry e[7];
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = 5000000ULL };
	nvrm_submit_result r = { .size = sizeof(r) };
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	uint64_t began;

	ch = setup_nops(&cl, &pb, 7, e);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_chan_slice_ns, NVRM_CHAN_SLICE_DEFAULT_NS);
	began = monotime();
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 5000000ULL), NVRM_E_TIMEOUT);
	CHECK(monotime() - began < 50000000ULL);

	CHECK_EQ(nvrm_chan_submit(ch, e + 1, 4, NULL, &r), NVRM_OK);
	began = monotime();
	CHECK_EQ(nvrm_chan_submit(ch, e + 5, 1, &o, &r), NVRM_E_TIMEOUT);
	CHECK(monotime() - began < 50000000ULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "ring space") != NULL);
	drain(ch, 8);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

/* A channel whose entry cannot be loaded does not strand the others: C waits
 * on a semaphore, B releases it and then faults, and C still completes. */
static void
test_auto_fault_scan(void)
{
	nvrm_gp_entry ec, eb[2];
	nvrm_submit_result rc_ = { .size = sizeof(rc_) };
	nvrm_submit_result rb = { .size = sizeof(rb) };
	test_buf pbc, pbb, sem;
	nvrm_client *cl;
	nvrm_chan *c, *b;

	setup();
	cl = open_client();
	c = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	b = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pbc, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &pbb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &sem, 4096), NVRM_OK);
	(void)put_sem_frame(&pbc, 0, sem.va, 1,
	    NVRM_SEM_ACQ_CIRC_GEQ | NVRM_SEM_PAYLOAD_64);
	(void)put_sem_frame(&pbb, 0, sem.va, 1,
	    NVRM_SEM_RELEASE | NVRM_SEM_PAYLOAD_64);
	ec = (nvrm_gp_entry){ .va = pbc.va, .dwords = 6 };
	eb[0] = (nvrm_gp_entry){ .va = pbb.va, .dwords = 6 };
	eb[1] = (nvrm_gp_entry){ .va = 0x1000, .dwords = 1 };
	CHECK_EQ(nvrm_chan_submit(c, &ec, 1, NULL, &rc_), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(c, rc_.point, 0), NVRM_E_TIMEOUT);
	/* the batch is placed; B dies while the doorbell runs it */
	CHECK_EQ(nvrm_chan_submit(b, eb, 2, NULL, &rb), NVRM_E_LOST);
	CHECK_EQ(rb.accepted, 2);
	check_dead(b, NVRM_FAKE_CHAN_ERR_MMU);
	CHECK_EQ(nvrm_chan_wait(c, rc_.point, 0), NVRM_OK);
	nvrm_chan_destroy(b);
	nvrm_chan_destroy(c);
	buf_release(cl, &sem);
	buf_release(cl, &pbb);
	buf_release(cl, &pbc);
	teardown(cl);
}

/* A fork child makes no backend call: it reads the state it has. */
static void
test_fork_no_backend(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_gp_entry e;
	nvrm_submit_result r = { .size = sizeof(r) };
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned space = 99;

	setup();
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 1);
	e = buf_entry(&pb, 0, 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	drain(ch, 2);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK(backend_calls > 0);
	backend_calls = 0;
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
	CHECK_EQ(space, 4);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	CHECK_EQ(st.submitted, 2);
	CHECK_EQ(st.completed, 1);
	CHECK_EQ(nvrm_chan_wait(ch, 0, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, 1, UINT64_MAX), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(ch, 2, 0), NVRM_E_DENIED);
	CHECK(strstr(nvrm_client_errmsg(cl), "fork() child") != NULL);
	CHECK_EQ(nvrm_chan_wait(ch, 3, UINT64_MAX), NVRM_E_DENIED);
	CHECK_EQ(backend_calls, 0);
	nvrm_getpid_hook = NULL;
	drain(ch, 2);
	CHECK_EQ(nvrm_chan_wait(ch, 2, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	cl->ops = saved;
	buf_release(cl, &pb);
	teardown(cl);
}
