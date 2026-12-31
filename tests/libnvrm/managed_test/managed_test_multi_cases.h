/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_multi_cases.h - several GPUs and channels in one session.
 * Included by managed_test.c, in order; not a file of its own.
 */

/* The newest GPU is first in the session's list: the older one leaves, and
 * the older channel of a GPU unregisters, in the middle of a list. */
static void
test_list_order(void)
{
	nvrm_managed *m;
	nvrm_chan *a, *b;
	nvrm_managed_info info = { 0 };

	setup(2);
	m = session(clients[0]);
	a = make_chan(clients[0]);
	b = make_chan(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], a), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[1], NULL), NVRM_OK);
	CHECK_EQ(nvrm_managed_chan_register(m, b), NVRM_OK);
	CHECK_EQ(nvrm_managed_chan_unregister(m, a), NVRM_OK);
	CHECK(a->managed == NULL && b->managed == m);
	CHECK_EQ(nvrm_managed_chan_register(m, a), NVRM_OK);
	/* destroying the older of two registered channels */
	nvrm_chan_destroy(b);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_OK);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.gpus, 1);
	CHECK_EQ(info.channels, 0);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* The handover with objects of several kinds: one the CPU does not map, one
 * too small to compare, and a channel of another client that dies too. */
static void
test_handover_kinds(void)
{
	nvrm_managed *m;
	nvrm_chan *c0, *c1;
	nvrm_mem *plain = NULL, *tiny = NULL;
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = 4096 };
	nvrm_mem_params big = { .kind = NVRM_MEM_SYSMEM, .bytes = 131072 };
	nvrm_mem *large = NULL;
	void *cpu = NULL;
	uint64_t bytes;

	setup(2);
	m = session(clients[0]);
	c0 = make_chan(clients[0]);
	c1 = make_chan(clients[1]);
	CHECK_EQ(nvrm_mem_alloc(clients[0], &mp, &plain), NVRM_OK);
	CHECK_EQ(nvrm_mem_alloc(clients[0], &mp, &tiny), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(tiny, NVRM_CPU_READ | NVRM_CPU_WRITE, &cpu),
	    NVRM_OK);
	CHECK_EQ(nvrm_mem_alloc(clients[0], &big, &large), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(large, NVRM_CPU_READ | NVRM_CPU_WRITE, &cpu),
	    NVRM_OK);
	bytes = tiny->bytes;
	tiny->bytes = 100;
	CHECK_EQ(add_gpu(m, clients[0], c0), NVRM_OK);
	tiny->bytes = bytes;
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[0]), NVRM_OK);
	/* the handover of one client kills the channels of every client of the
	 * fake device: only its own are checked */
	nvrm_fake_uvm_handover(NVRM_FAKE_UVM_HANDOVER_KILL_CHANNEL);
	CHECK_EQ(add_gpu(m, clients[0], c0), NVRM_E_IO);
	nvrm_fake_uvm_handover(NVRM_FAKE_UVM_HANDOVER_CLEAN);
	(void)c1;
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

/* Three GPUs: a reservation in the allocator of one of them stops a search
 * that the others took the address for, and what they took is given back. */
static void
test_three_gpus(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info a, b;
	nvrm_va_params vp;
	uint64_t va = 0, page = (uint64_t)getpagesize();
	int rc;

	setup(3);
	nvrm_fake_inject_va_granule(4096);	/* the test's own addresses: a part whose granule is 4 KiB */
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[1], NULL), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[2], NULL), NVRM_OK);
	/* the oldest GPU holds the first 64 MiB: every candidate fails there
	 * after the middle GPU took it */
	vp = (nvrm_va_params){ .bytes = 64ULL << 20,
	    .fixed = clients[0]->va_base };
	CHECK_EQ(nvrm_va_reserve(clients[0], &vp, &va), NVRM_OK);
	alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_E_BUSY);
	CHECK_EQ(nvrm_va_release(clients[0], va), NVRM_OK);
	/* the same with a fixed address */
	vp = (nvrm_va_params){ .bytes = page, .fixed = 0x40000000ULL };
	CHECK_EQ(nvrm_va_reserve(clients[1], &vp, &va), NVRM_OK);
	alloc_range(m, page, 0x40000000ULL, &rc);
	CHECK_EQ(rc, NVRM_E_BUSY);
	CHECK_EQ(nvrm_va_release(clients[1], va), NVRM_OK);
	a = alloc_range(m, page, 0x40000000ULL, NULL);
	/* a new GPU whose allocator holds the second of two ranges' addresses
	 * cannot join, and the first range's address is given back */
	b = alloc_range(m, page, 0, NULL);
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[2]), NVRM_OK);
	vp = (nvrm_va_params){ .bytes = page, .fixed = a.addr };
	CHECK_EQ(nvrm_va_reserve(clients[2], &vp, &va), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[2], NULL), NVRM_E_BUSY);
	CHECK_EQ(nvrm_va_release(clients[2], va), NVRM_OK);
	vp.fixed = b.addr;
	CHECK_EQ(nvrm_va_reserve(clients[2], &vp, &va), NVRM_OK);
	CHECK_EQ(nvrm_va_release(clients[2], va), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}
