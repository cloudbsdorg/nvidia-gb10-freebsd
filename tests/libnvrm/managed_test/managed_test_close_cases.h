/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_close_cases.h - teardown.  Included by managed_test.c, in
 * order; not a file of its own.
 */

/* Unmap, unregister in the reverse order, close the descriptors. */
static void
test_close_order(void)
{
	nvrm_managed *m;
	nvrm_chan *c0, *c1;
	nvrm_managed_range_info a, b;
	nvrm_managed_info info = { 0 };

	setup(2);
	m = session(clients[0]);
	c0 = make_chan(clients[0]);
	c1 = make_chan(clients[1]);
	CHECK_EQ(add_gpu(m, clients[0], c0), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[1], c1), NVRM_OK);
	a = alloc_range(m, 4096, 0, NULL);
	b = alloc_range(m, 4096, 0, NULL);
	nvrm_fake_uvm_log_clear();
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	/* the ranges (newest first), then the GPUs newest first, each one's
	 * channel, VA space, GPU, then the descriptors */
	EXPECT_LOG(OP(RANGE_UNMAP), OP(RANGE_UNMAP),
	    OP(CHAN_UNREGISTER), OP(VASPACE_UNREGISTER), OP(GPU_UNREGISTER),
	    OP(CHAN_UNREGISTER), OP(VASPACE_UNREGISTER), OP(GPU_UNREGISTER),
	    OP(MM_UNBIND), OP(NODE_CLOSE));
	CHECK(!is_mapped(a.addr));
	CHECK(!is_mapped(b.addr));
	CHECK_EQ(ustats().leaked, 0);
	CHECK(clients[0]->managed == NULL && clients[1]->managed == NULL);
	CHECK(c0->managed == NULL && c1->managed == NULL);
	expect_clean();
	/* the clients are fine: a new session works on them */
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], c0), NVRM_OK);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

static void
test_close_repeated(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info ri;
	nvrm_managed_info info = { 0 };
	nvrm_managed_gpu_params gp = { 0 };
	nvrm_managed_alloc_params ap = { .bytes = 4096 };

	setup(1);
	CHECK_EQ(nvrm_managed_close(NULL, NULL, 0), NVRM_OK);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	/* the handle is gone: every call refuses it, none reads freed memory */
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_gpu_add(m, clients[0], &gp), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_alloc(m, &ap, &ri), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_free(m, 4096), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_range_get(m, 4096, &ri), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_chan_register(m, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(m), "closed") != NULL);
	/* closing the client after the session, twice, is the client's own */
	nvrm_client_close(clients[0]);
	clients[0] = NULL;
	nclients = 0;
	expect_clean();
	teardown();
}

/* A refused unregistration does not stop the rest: the first refusal is the
 * answer, the descriptors close, and nothing is left on this side. */
static void
test_close_failures(void)
{
	static const int ops[] = { OP(RANGE_UNMAP), OP(CHAN_UNREGISTER),
	    OP(VASPACE_UNREGISTER), OP(GPU_UNREGISTER) };
	nvrm_managed *m;
	nvrm_chan *ch;
	unsigned i;

	setup(1);
	ch = make_chan(clients[0]);
	for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
		m = session(clients[0]);
		CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
		(void)alloc_range(m, 4096, 0, NULL);
		nvrm_fake_uvm_log_clear();
		nvrm_fake_uvm_fail(ops[i], 1, i % 2 ? NVRM_FAKE_UVM_FAIL_STATUS
		    : NVRM_FAKE_UVM_FAIL_SYSCALL);
		CHECK_EQ(nvrm_managed_close(m, NULL, 0), i % 2 ? NVRM_E_RM : NVRM_E_IO);
		CHECK_EQ(ustats().nodes, 0);
		CHECK_EQ(ustats().bound, 0);
		CHECK(clients[0]->managed == NULL);
		CHECK(ch->managed == NULL);
		CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_E_INVAL);
		/* the failed step is in the log, and the later steps ran */
		{
			int got[LOG_MAX];
			unsigned n = get_log(got), k, seen = 0;

			for (k = 0; k < n; k++)
				seen += got[k] == -ops[i];
			CHECK_EQ(seen, 1);
			CHECK_EQ(got[n - 1], OP(NODE_CLOSE));
		}
		nvrm_fake_uvm_reset();
	}
	teardown();
}

/* Work that does not drain keeps the session open; a retry closes it. */
static void
test_close_drain(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_managed_range_info ri;
	nvrm_managed_info info = { 0 };

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	ri = alloc_range(m, 4096, 0, NULL);
	ch->submitted++;		/* a launch that never finishes */
	nvrm_fake_uvm_log_clear();
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_E_BUSY);
	CHECK(strstr(nvrm_managed_errmsg(m), "did not drain") != NULL);
	EXPECT_LOG();			/* nothing was unmapped or unregistered */
	CHECK(is_mapped(ri.addr));
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.ranges, 1);
	CHECK_EQ(info.channels, 1);
	/* the GPU cannot leave either */
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_E_BUSY);
	/* it finishes: the semaphore reaches the point the drain waits for */
	*(volatile uint64_t *)((char *)ch->cpu + NVRM_CHAN_SEM_OFF(ch->entries))
	    = ch->submitted;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	ch->completed = ch->submitted;
	expect_clean();
	/* a channel that died is not waited for */
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	ch->submitted++;
	ch->state = NVRM_CHAN_DEAD;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	ch->state = NVRM_CHAN_ALIVE;
	ch->completed = ch->submitted;
	expect_clean();
	teardown();
}

/* The client closes first: it leaves the session before its channels and
 * RM handles go, and the session carries on without it. */
static void
test_client_close_first(void)
{
	nvrm_managed *m;
	nvrm_chan *c0, *c1;
	nvrm_managed_range_info a;
	nvrm_managed_info info = { 0 };

	setup(2);
	m = session(clients[0]);
	c0 = make_chan(clients[0]);
	c1 = make_chan(clients[1]);
	CHECK_EQ(add_gpu(m, clients[0], c0), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[1], c1), NVRM_OK);
	a = alloc_range(m, 4096, 0, NULL);
	nvrm_fake_uvm_log_clear();
	nvrm_client_close(clients[1]);
	clients[1] = NULL;
	EXPECT_LOG(OP(CHAN_UNREGISTER), OP(VASPACE_UNREGISTER),
	    OP(GPU_UNREGISTER));
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.gpus, 1);
	CHECK_EQ(info.channels, 1);
	CHECK_EQ(info.ranges, 1);
	CHECK(is_mapped(a.addr));
	/* the last client closes: the session has no GPU, its range stays */
	nvrm_fake_uvm_fail(OP(GPU_UNREGISTER), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	nvrm_client_close(clients[0]);
	CHECK(strstr(nvrm_managed_errmsg(m), "UVM_UNREGISTER_GPU") != NULL);
	clients[0] = NULL;
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.gpus, 0);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	CHECK(!is_mapped(a.addr));
	nclients = 0;
	expect_clean();
	teardown();
}

/* Destroying a channel unregisters it first. */
static void
test_chan_destroy(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_managed_info info = { 0 };

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	nvrm_fake_uvm_log_clear();
	nvrm_chan_destroy(ch);
	EXPECT_LOG(OP(CHAN_UNREGISTER));
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.channels, 0);
	CHECK_EQ(info.gpus, 1);
	/* a refusal defers destruction until unregister succeeds */
	ch = make_chan(clients[0]);
	CHECK_EQ(nvrm_managed_chan_register(m, ch), NVRM_OK);
	nvrm_fake_uvm_fail(OP(CHAN_UNREGISTER), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	nvrm_chan_destroy(ch);
	CHECK(strstr(nvrm_managed_errmsg(m), "UVM_UNREGISTER_CHANNEL") != NULL);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.channels, 1);
	nvrm_chan_destroy(ch);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.channels, 0);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* A fork child may close what it holds, and no more: no request reaches the
 * device from it, only its own descriptors close. */
static void
test_child_close(void)
{
	nvrm_managed *m;
	nvrm_chan *ch;
	nvrm_managed_range_info ri;
	nvrm_managed_info info = { 0 };

	setup(1);
	m = session(clients[0]);
	ch = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], ch), NVRM_OK);
	ri = alloc_range(m, 4096, 0, NULL);
	nvrm_fake_uvm_log_clear();
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_E_DENIED);
	nvrm_managed_chan_release(ch);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	nvrm_getpid_hook = NULL;
	EXPECT_LOG(OP(MM_UNBIND), OP(NODE_CLOSE));
	CHECK(clients[0]->managed == NULL);
	CHECK(ch->managed == NULL);
	/* the simulated child never unmapped the parent's range */
	CHECK(is_mapped(ri.addr));
	(void)munmap((void *)(uintptr_t)ri.addr, (size_t)ri.length);
	/* the same for a client that closes in the child */
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	nvrm_fake_uvm_log_clear();
	nvrm_getpid_hook = other_pid;
	nvrm_client_close(clients[0]);
	clients[0] = NULL;
	nclients = 0;
	nvrm_getpid_hook = NULL;
	EXPECT_LOG();
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.gpus, 0);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}
