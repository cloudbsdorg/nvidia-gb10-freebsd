/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_semaphores_cases.h - 4 test cases: semaphores, create_arguments, submit_arguments, ... of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

/* i: host releases and acquires synchronize two channels in both directions. */
static void
test_semaphores(void)
{
	nvrm_gp_entry ea[2], eb[2];
	nvrm_submit_result ra = { .size = sizeof(ra) };
	nvrm_submit_result rb = { .size = sizeof(rb) };
	nvrm_fake_chan_counts_t ca, cb;
	test_buf pba, pbb, sem;
	nvrm_client *cl;
	nvrm_chan *a, *b;
	uint64_t value;
	uint32_t pos;

	setup();
	cl = open_client();
	a = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	b = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pba, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &pbb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &sem, 4096), NVRM_OK);
	pos = put_sem_frame(&pba, 0, sem.va, 0x100000001ULL,
	    NVRM_SEM_RELEASE | NVRM_SEM_PAYLOAD_64);
	pos = put_sem_frame(&pba, pos, sem.va, 2, NVRM_SEM_RELEASE);
	pos = put_sem_frame(&pba, pos, sem.va, 0x100000002ULL,
	    NVRM_SEM_ACQUIRE | NVRM_SEM_PAYLOAD_64);
	/* A narrow acquire compares only the low payload word. */
	pos = put_sem_frame(&pba, pos, sem.va, 0xdeadbeef00000002ULL,
	    NVRM_SEM_ACQUIRE);
	pos = put_sem_frame(&pba, pos, sem.va, 0x100000002ULL,
	    NVRM_SEM_ACQ_CIRC_GEQ | NVRM_SEM_PAYLOAD_64);
	pos = put_sem_frame(&pba, pos, sem.va, 0x100000003ULL,
	    NVRM_SEM_ACQ_CIRC_GEQ | NVRM_SEM_PAYLOAD_64);
	CHECK_EQ(pos, 36);
	(void)put_sem_frame(&pba, pos, sem.va, 0x100000004ULL,
	    NVRM_SEM_RELEASE | NVRM_SEM_PAYLOAD_64);
	(void)put_sem_frame(&pbb, 0, sem.va, 0x100000003ULL,
	    NVRM_SEM_RELEASE | NVRM_SEM_PAYLOAD_64);
	(void)put_sem_frame(&pbb, 6, sem.va, 0x100000004ULL,
	    NVRM_SEM_ACQUIRE | NVRM_SEM_PAYLOAD_64);
	ea[0] = (nvrm_gp_entry){ .va = pba.va, .dwords = 36 };
	ea[1] = (nvrm_gp_entry){ .va = pba.va + 36 * 4, .dwords = 6 };
	eb[0] = (nvrm_gp_entry){ .va = pbb.va, .dwords = 6 };
	eb[1] = (nvrm_gp_entry){ .va = pbb.va + 6 * 4, .dwords = 6 };
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_submit(a, ea, 2, NULL, &ra), NVRM_OK);
	CHECK_EQ(nvrm_chan_submit(b, eb, 2, NULL, &rb), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(a, 1), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(a).acquires, 4);
	CHECK_EQ(nvrm_mem_read(sem.mem, 0, &value, sizeof(value)), NVRM_OK);
	CHECK_EQ(value, 0x100000002ULL);
	CHECK_EQ(nvrm_fake_chan_step(b, 1), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(b, 1), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_counts(b).acquires, 1);
	CHECK_EQ(nvrm_fake_chan_step(a, 2), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(b, 1), NVRM_OK);
	drain(a, 4);
	drain(b, 4);
	CHECK_EQ(nvrm_chan_wait(a, ra.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_chan_wait(b, rb.point, 0), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(sem.mem, 0, &value, sizeof(value)), NVRM_OK);
	CHECK_EQ(value, 0x100000004ULL);
	ca = nvrm_fake_chan_counts(a);
	cb = nvrm_fake_chan_counts(b);
	CHECK_EQ(ca.releases, 4); /* three host releases plus the core release */
	CHECK_EQ(cb.releases, 2); /* one host release plus the core release */
	CHECK_EQ(ca.methods, 8 * 5 + 1); /* only the waiting acquire is retried */
	CHECK_EQ(cb.methods, 3 * 5 + 1);
	CHECK(ca.acquires >= 4);
	CHECK(cb.acquires >= 1);
	nvrm_chan_destroy(a);
	nvrm_chan_destroy(b);
	buf_release(cl, &sem);
	buf_release(cl, &pbb);
	buf_release(cl, &pba);
	teardown(cl);
}

static void
expect_bad_create(nvrm_client *cl, nvrm_chan_params p, const char *message)
{
	nvrm_chan *ch = (nvrm_chan *)(uintptr_t)1;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_INVAL);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), message) != NULL);
}

static void
test_create_arguments(void)
{
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_chan_info info = { .size = sizeof(info) };
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_client *cl, *plain;
	nvrm_chan *ch;

	setup();
	cl = open_client();
	p.size = 1;
	expect_bad_create(cl, p, "params.size");
	p.size = 0;
	p.engines = 0;
	expect_bad_create(cl, p, "engines");
	p.engines = 0x20;
	expect_bad_create(cl, p, "engines");
	p.engines = NVRM_ENG_COMPUTE;
	p.flags = 1;
	expect_bad_create(cl, p, "flags");
	p.flags = 0;
	p.entries = 7;
	expect_bad_create(cl, p, "entries");
	p.entries = 9;
	expect_bad_create(cl, p, "entries");
	p.entries = 65536;
	expect_bad_create(cl, p, "entries");
	p.entries = 0;
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 0);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.entries, NVRM_CHAN_ENTRIES_DEFAULT);
	nvrm_chan_destroy(ch);
	ch = make_chan(cl, NVRM_ENG_3D | NVRM_ENG_COMPUTE | NVRM_ENG_I2M |
	    NVRM_ENG_2D | NVRM_ENG_COPY, 8);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.subch_class[0], NVRM_FAKE_CLASS_3D);
	CHECK_EQ(info.subch_class[1], NVRM_FAKE_CLASS_COMPUTE);
	CHECK_EQ(info.subch_class[2], NVRM_FAKE_CLASS_I2M);
	CHECK_EQ(info.subch_class[3], NVRM_FAKE_CLASS_2D);
	CHECK_EQ(info.subch_class[4], NVRM_FAKE_CLASS_COPY);
	nvrm_chan_destroy(ch);

	plain = open_client_flags(0);
	ch = (nvrm_chan *)(uintptr_t)1;
	CHECK_EQ(nvrm_chan_create(plain, &p, &ch), NVRM_E_DENIED);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(plain), "NVRM_OPEN_ALLOW_MAP") != NULL);
	nvrm_client_close(plain);

	saved = cl->ops;
	be = *saved;
	be.chan = NULL;
	cl->ops = &be;
	ch = (nvrm_chan *)(uintptr_t)1;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "no channels") != NULL);
	cl->ops = saved;
	teardown(cl);
}

static void
expect_bad_submit(nvrm_chan *ch, const nvrm_gp_entry *e, unsigned n,
    const nvrm_submit_opts *o, const char *message)
{
	nvrm_submit_result r = { .size = sizeof(r) };

	CHECK_EQ(nvrm_chan_submit(ch, e, n, o, &r), NVRM_E_INVAL);
	CHECK_EQ(r.accepted, 0);
	CHECK_EQ(r.point, 0);
	CHECK(strstr(nvrm_client_errmsg(ch->cl), message) != NULL);
}

static void
test_submit_arguments(void)
{
	nvrm_gp_entry e[8] = { { .va = 0x1000, .dwords = 1 } };
	nvrm_submit_opts o = { .size = sizeof(o), .timeout_ns = 0 };
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_chan_info info = { .size = sizeof(info) };
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned space = 0, i;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 8);
	for (i = 0; i < 8; i++)
		e[i] = buf_entry(&pb, i, 0);
	CHECK_EQ(nvrm_chan_gp_space(ch, &space), NVRM_OK);
	CHECK_EQ(space, 6);
	o.size = 1;
	expect_bad_submit(ch, e, 1, &o, "opts.size");
	o.size = sizeof(o);
	o.flags = 2;
	expect_bad_submit(ch, e, 1, &o, "flags");
	o.flags = 0;
	r.size = 1;
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &o, &r), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "result.size") != NULL);
	expect_bad_submit(ch, NULL, 0, &o, "at least one");
	e[0].va = 0;
	expect_bad_submit(ch, e, 1, &o, "element 0");
	e[0].va = 2;
	expect_bad_submit(ch, e, 1, &o, "element 0");
	e[0].va = 1ULL << 40;
	expect_bad_submit(ch, e, 1, &o, "element 0");
	e[0] = buf_entry(&pb, 0, 0);
	e[0].dwords = 0;
	expect_bad_submit(ch, e, 1, &o, "dword count");
	e[0].dwords = 1U << 21;
	expect_bad_submit(ch, e, 1, &o, "dword count");
	e[0].dwords = 1;
	e[0].flags = 4;
	expect_bad_submit(ch, e, 1, &o, "unknown flags");
	e[0].flags = NVRM_GP_INCOMPLETE;
	expect_bad_submit(ch, e, 1, &o, "without a terminator");
	e[0].flags = 0;
	st.size = 1;
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "status.size") != NULL);
	info.size = 1;
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "info.size") != NULL);

	nvrm_fake_chan_manual(1);
	r.size = sizeof(r);
	CHECK_EQ(nvrm_chan_submit(ch, e, 8, &o, &r), NVRM_E_TIMEOUT);
	CHECK_EQ(r.accepted, 6);
	CHECK_EQ(r.point, 1);
	CHECK(strstr(nvrm_client_errmsg(cl), "ring space") != NULL);
	/* the message names what blocks: the slots the next element needs
	 * and the slots free, the point the ring is full until and the
	 * progress, and the next step; the get offset is no part of it */
	CHECK(strstr(nvrm_client_errmsg(cl), "need 2 slots, 0 free; full until "
	    "point 1 (progress 0): wait for it, or check the GPU runs") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "held by batch 0") == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "the get is") == NULL);
	/* the whole message fits the client's buffer (it is not cut) */
	CHECK(strlen(nvrm_client_errmsg(cl)) < sizeof(cl->errmsg) - 1);
	drain(ch, 7);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	r.size = sizeof(r);
	CHECK_EQ(nvrm_chan_submit(ch, e + 6, 2, &o, &r), NVRM_OK);
	CHECK_EQ(r.accepted, 2);
	CHECK_EQ(r.point, 2);
	drain(ch, 3);
	CHECK_EQ(nvrm_chan_wait(ch, r.point, 0), NVRM_OK);
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	teardown(cl);
}

static void
swap_destroy_ops(nvrm_client *cl, nvrm_backend_ops *be, nvrm_chan_ops *co,
    const nvrm_backend_ops **saved)
{
	*saved = cl->ops;
	*co = nvrm_fake_chan_ops;
	co->destroy = counting_destroy;
	co->quiesce = counting_quiesce;
	co->forget = counting_forget;
	co->gp_get = counting_gp_get;
	co->error = counting_error;
	co->progress_gen = counting_gen;
	co->wait = counting_wait;
	*be = **saved;
	be->chan = co;
	cl->ops = be;
	destroy_calls = 0;
	backend_calls = 0;
	forget_calls = 0;
	quiesce_calls = 0;
	destroy_fails = 0;
}

/* m: a child drops records only; client close destroys a live channel. */
static void
test_fork_and_close(void)
{
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_client_stats before, after;
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_bchan *backend;
	test_buf pb;
	nvrm_client *cl;
	nvrm_chan *ch, *extra;
	char err[160];

	setup();
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	make_nops(&pb, 1);
	backend = ch->b;
	before = client_stats(cl);
	nvrm_getpid_hook = other_pid;
	extra = (nvrm_chan *)(uintptr_t)1;
	CHECK_EQ(nvrm_chan_create(cl, &p, &extra), NVRM_E_DENIED);
	CHECK(extra == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "it may only release what it "
	    "holds and close the client") != NULL);
	CHECK_EQ(nvrm_chan_submit(ch, &(nvrm_gp_entry){ .va = pb.va,
	    .dwords = 1 }, 1, NULL, &r), NVRM_E_DENIED);
	CHECK_EQ(nvrm_chan_kick(ch), NVRM_E_DENIED);
	nvrm_chan_destroy(ch);
	CHECK_EQ(destroy_calls, 0);
	after = client_stats(cl);
	CHECK_EQ(after.live_channels, before.live_channels - 1);
	CHECK_EQ(after.live_mem, before.live_mem - 1);
	CHECK_EQ(after.live_reservations, before.live_reservations - 1);
	CHECK_EQ(after.live_gpu_maps, before.live_gpu_maps - 2);
	CHECK_EQ(after.live_cpu_maps, before.live_cpu_maps - 1);
	nvrm_getpid_hook = NULL;
	CHECK_EQ(co.destroy(backend, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(destroy_calls, 1);
	cl->ops = saved;
	buf_release(cl, &pb);
	teardown(cl);

	setup();
	cl = open_client();
	swap_destroy_ops(cl, &be, &co, &saved);
	(void)make_chan(cl, NVRM_ENG_COMPUTE, 8);
	nvrm_client_close(cl);
	CHECK_EQ(destroy_calls, 1);
	teardown(NULL);
}
