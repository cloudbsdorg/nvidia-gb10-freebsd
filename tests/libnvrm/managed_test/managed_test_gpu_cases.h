/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_gpu_cases.h - GPUs and channels in a session.  Included by
 * managed_test.c, in order; not a file of its own.
 */

static void
test_gpu_order(void)
{
	nvrm_managed *m;
	nvrm_managed_info info = { 0 };
	nvrm_chan *ch;

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	nvrm_fake_uvm_log_clear();
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	EXPECT_LOG(OP(GPU_UUID), OP(GPU_REGISTER), OP(VASPACE_REGISTER),
	    OP(CHAN_REGISTER));
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.gpus, 1);
	CHECK_EQ(info.channels, 1);
	CHECK(clients[0]->managed == m);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	CHECK(clients[0]->managed == NULL);
	expect_clean();
	teardown();
}

/* One failure after each acquired resource: what was taken is given back in
 * the reverse order, and the client is free to join again. */
static void
test_gpu_failures(void)
{
	static const struct {
		int	op;
		int	kind;
		int	rc;
		int	log[8];
	} cases[] = {
		{ OP(GPU_UUID), NVRM_FAKE_UVM_FAIL_STATUS, NVRM_E_RM,
		    { -OP(GPU_UUID), 0 } },
		{ OP(GPU_REGISTER), NVRM_FAKE_UVM_FAIL_SYSCALL, NVRM_E_IO,
		    { OP(GPU_UUID), -OP(GPU_REGISTER), 0 } },
		{ OP(VASPACE_REGISTER), NVRM_FAKE_UVM_FAIL_STATUS, NVRM_E_RM,
		    { OP(GPU_UUID), OP(GPU_REGISTER), -OP(VASPACE_REGISTER),
		    OP(GPU_UNREGISTER), 0 } },
		{ OP(CHAN_REGISTER), NVRM_FAKE_UVM_FAIL_SYSCALL, NVRM_E_IO,
		    { OP(GPU_UUID), OP(GPU_REGISTER), OP(VASPACE_REGISTER),
		    -OP(CHAN_REGISTER), OP(VASPACE_UNREGISTER),
		    OP(GPU_UNREGISTER), 0 } },
	};
	nvrm_managed *m;
	nvrm_chan *ch;
	unsigned i, k;
	int got[LOG_MAX], n;

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		nvrm_fake_uvm_log_clear();
		nvrm_fake_uvm_fail(cases[i].op, 1, cases[i].kind);
		CHECK_EQ(add_gpu(m, clients[0], ch), cases[i].rc);
		n = (int)get_log(got);
		for (k = 0; cases[i].log[k] != 0; k++)
			;
		CHECK_EQ(n, k);
		CHECK(memcmp(got, cases[i].log, k * sizeof(int)) == 0);
		CHECK_EQ(ustats().gpus, 0);
		CHECK_EQ(ustats().vaspaces, 0);
		CHECK_EQ(ustats().chans, 0);
		CHECK(clients[0]->managed == NULL);
		CHECK(ch->managed == NULL);
		CHECK(strstr(nvrm_managed_errmsg(m), cases[i].rc == NVRM_E_IO ?
		    "system call" : "rmStatus") != NULL);
	}
	/* and the client joins afterwards */
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

static void
test_gpu_refusals(void)
{
	nvrm_managed_gpu_params badsize = { 9, 0, NULL },
	    badflag = { 0, 1, NULL };
	nvrm_managed *m, *m2;
	nvrm_chan *other;
	nvrm_managed_params mp = { 0, 0 };
	char err[200];

	setup(2);
	m = session(clients[0]);
	CHECK_EQ(nvrm_managed_gpu_add(NULL, clients[0], &badsize),
	    NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_gpu_add(m, (nvrm_client *)&badsize, &badsize),
	    NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(m), "live client") != NULL);
	CHECK_EQ(nvrm_managed_gpu_add(m, clients[0], NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_gpu_add(m, clients[0], &badsize), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_gpu_add(m, clients[0], &badflag), NVRM_E_INVAL);
	other = make_chan(clients[1]);
	CHECK_EQ(add_gpu(m, clients[0], other), NVRM_E_INVAL);
	/* a client of another process, another backend, a full session */
	clients[1]->owner.pid++;
	CHECK_EQ(add_gpu(m, clients[1], NULL), NVRM_E_DENIED);
	clients[1]->owner.pid--;
	{
		nvrm_mem_ops copy = *clients[1]->mops;
		nvrm_uvm_ops other = *copy.uvm;
		const nvrm_mem_ops *saved = clients[1]->mops;

		copy.uvm = &other;
		clients[1]->mops = &copy;
		CHECK_EQ(add_gpu(m, clients[1], NULL), NVRM_E_INVAL);
		clients[1]->mops = saved;
	}
	m->ngpus = NVRM_MAX_GPUS;
	CHECK_EQ(add_gpu(m, clients[1], NULL), NVRM_E_RANGE);
	m->ngpus = 0;
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	/* the client is in a session already; so is the GPU */
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_E_BUSY);
	m2 = NULL;
	CHECK_EQ(nvrm_managed_open(clients[1], &mp, &m2, err, sizeof(err)),
	    NVRM_OK);
	CHECK_EQ(add_gpu(m2, clients[0], NULL), NVRM_E_BUSY);
	/* a second client on the same GPU has the same UUID */
	{
		nvrm_open_opts oo = { .flags = NVRM_OPEN_ALLOW_MAP };
		nvrm_client *twin = NULL;

		CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &oo, &twin,
		    err, sizeof(err)), NVRM_OK);
		CHECK_EQ(add_gpu(m, twin, NULL), NVRM_E_BUSY);
		CHECK(strstr(nvrm_managed_errmsg(m), "already") != NULL);
		nvrm_client_close(twin);
	}
	CHECK_EQ(nvrm_managed_close(m2, NULL, 0), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* One handover that changes the client's own objects: it is refused, and the
 * registrations are undone, newest first.  Each mode has a client of its own:
 * what the first one scribbled on would otherwise be what the second finds. */
static void
handover_refused(int mode)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_mem *mem = NULL;
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = 8192 };
	void *cpu = NULL;
	uint8_t seed[17] = "code and buffers";

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(nvrm_mem_alloc(clients[0], &mp, &mem), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(mem, NVRM_CPU_READ | NVRM_CPU_WRITE, &cpu),
	    NVRM_OK);
	CHECK_EQ(nvrm_mem_write(mem, 0, seed, sizeof(seed)), NVRM_OK);
	nvrm_fake_uvm_log_clear();
	nvrm_fake_uvm_handover(mode);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_E_IO);
	CHECK(strstr(nvrm_managed_errmsg(m), "changed the client's objects") != NULL);
	EXPECT_LOG(OP(GPU_UUID), OP(GPU_REGISTER), OP(VASPACE_REGISTER),
	    OP(VASPACE_UNREGISTER), OP(GPU_UNREGISTER));
	CHECK_EQ(ustats().gpus, 0);
	CHECK(clients[0]->managed == NULL);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

/* Registering the VA space hands the page directory over: what the client
 * made before must be as it was before mixed use is enabled. */
static void
test_handover(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_mem *mem = NULL;
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = 8192 };
	void *cpu = NULL;
	nvrm_managed_info info = { 0 };
	nvrm_client_stats st, st0;

	handover_refused(NVRM_FAKE_UVM_HANDOVER_CLOBBER);
	handover_refused(NVRM_FAKE_UVM_HANDOVER_KILL_CHANNEL);
	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(nvrm_mem_alloc(clients[0], &mp, &mem), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(mem, NVRM_CPU_READ | NVRM_CPU_WRITE, &cpu),
	    NVRM_OK);
	st0.size = sizeof(st0);
	CHECK_EQ(nvrm_client_stats_get(clients[0], &st0), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.gpus, 1);
	/* existing objects are untouched by the session: same counts */
	st.size = sizeof(st);
	CHECK_EQ(nvrm_client_stats_get(clients[0], &st), NVRM_OK);
	CHECK_EQ(st.live_mem, st0.live_mem);
	CHECK_EQ(st.live_channels, st0.live_channels);
	CHECK_EQ(st.live_gpu_maps, st0.live_gpu_maps);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	/* work still running at the handover is refused before the GPU is
	 * registered */
	m = session(clients[0]);
	ch->submitted++;
	nvrm_fake_uvm_log_clear();
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_E_BUSY);
	EXPECT_LOG(OP(GPU_UUID));
	CHECK(strstr(nvrm_managed_errmsg(m), "idle") != NULL);
	ch->submitted--;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

static void
test_chan_register(void)
{
	nvrm_managed *m, *m2;
	nvrm_chan *a, *b;
	nvrm_managed_params mp = { 0, 0 };
	nvrm_managed_info info = { 0 };
	char err[200];

	setup(2);
	m = session(clients[0]);
	a = make_chan(clients[0]);
	b = make_chan(clients[1]);
	CHECK_EQ(nvrm_managed_chan_register(m, a), NVRM_E_INVAL);	/* no GPU */
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	CHECK_EQ(nvrm_managed_chan_register(NULL, a), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_chan_register(m, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_chan_register(m, b), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_chan_register(m, a), NVRM_OK);
	CHECK_EQ(nvrm_managed_chan_register(m, a), NVRM_E_BUSY);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.channels, 1);
	/* a channel of one session is not another's */
	m2 = NULL;
	CHECK_EQ(nvrm_managed_open(clients[1], &mp, &m2, err, sizeof(err)),
	    NVRM_OK);
	CHECK_EQ(add_gpu(m2, clients[1], NULL), NVRM_OK);
	CHECK_EQ(nvrm_managed_chan_unregister(m2, a), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_chan_unregister(m, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_chan_unregister(NULL, a), NVRM_E_INVAL);
	/* a refused unregistration leaves the channel registered */
	nvrm_fake_uvm_fail(OP(CHAN_UNREGISTER), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	CHECK_EQ(nvrm_managed_chan_unregister(m, a), NVRM_E_RM);
	CHECK(a->managed == m);
	CHECK_EQ(nvrm_managed_chan_unregister(m, a), NVRM_OK);
	CHECK(a->managed == NULL);
	CHECK_EQ(nvrm_managed_chan_unregister(m, a), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_chan_register(m2, b), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m2, NULL, 0), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* The bounds of a channel's resources: inside the GPU's VA space, and no
 * overflow. */
static void
test_chan_bounds(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	uint64_t ring;

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	ring = ch->ring_va;
	ch->ring_va = 0;
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_E_RANGE);
	ch->ring_va = clients[0]->va_base - 1;
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_E_RANGE);
	ch->ring_va = UINT64_MAX - 4;		/* base + length overflows */
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_E_RANGE);
	ch->ring_va = clients[0]->va_end - 8;	/* ends past the space */
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_E_RANGE);
	CHECK_EQ(ustats().chans, 0);
	ch->ring_va = ring;
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* The session belongs to the process that opened it. */
static void
test_ownership(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_managed_range_info ri;
	int rc;

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	ri = alloc_range(m, 4096, 0, NULL);
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_E_DENIED);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_E_DENIED);
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_E_DENIED);
	CHECK_EQ(nvrm_managed_chan_unregister(m, ch), NVRM_E_DENIED);
	alloc_range(m, 4096, 0, &rc);
	CHECK_EQ(rc, NVRM_E_DENIED);
	CHECK_EQ(nvrm_managed_free(m, ri.addr), NVRM_E_DENIED);
	CHECK(strstr(nvrm_managed_errmsg(m), "did not open") != NULL);
	nvrm_getpid_hook = NULL;
	CHECK_EQ(nvrm_managed_free(m, ri.addr), NVRM_OK);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_OK);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* A rollback that fails too does not hide why the addition failed: the code
 * is the first failure's, the message tells both and the way out. */
static void
test_add_rollback_message(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	nvrm_fake_uvm_handover(NVRM_FAKE_UVM_HANDOVER_CLOBBER);
	nvrm_fake_uvm_fail(OP(GPU_UNREGISTER), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_E_IO);
	CHECK(strstr(nvrm_managed_errmsg(m), "changed the client's objects") !=
	    NULL);
	CHECK(strstr(nvrm_managed_errmsg(m), "rollback failed too") != NULL);
	CHECK(strstr(nvrm_managed_errmsg(m), "nvrm_managed_gpu_remove") !=
	    NULL);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}
