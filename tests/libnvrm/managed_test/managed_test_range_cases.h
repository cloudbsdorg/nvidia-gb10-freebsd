/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_test_range_cases.h - managed ranges.  Included by managed_test.c,
 * in order; not a file of its own.
 */

static void
test_alloc_basic(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info ri, got = { 0 };
	nvrm_managed_info info = { 0 };
	uint64_t page = (uint64_t)getpagesize();
	volatile uint8_t *p;

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	nvrm_fake_uvm_log_clear();
	ri = alloc_range(m, 3 * page + 7, 0, NULL);
	expect_only(OP(RANGE_MAP));
	/* the requested and the rounded length are both kept */
	CHECK_EQ(ri.requested, 3 * page + 7);
	CHECK_EQ(ri.length, 4 * page);
	CHECK_EQ(ri.addr % NVRM_MANAGED_HUGE_PAGE, 0);
	p = (volatile uint8_t *)(uintptr_t)ri.addr;
	p[0] = 0x5a;
	p[ri.length - 1] = 0xa5;
	CHECK_EQ(p[0], 0x5a);
	CHECK_EQ(nvrm_managed_range_get(m, ri.addr + page, &got), NVRM_OK);
	CHECK_EQ(got.addr, ri.addr);
	CHECK_EQ(got.length, ri.length);
	CHECK_EQ(nvrm_managed_range_get(m, ri.addr + ri.length, &got),
	    NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_range_get(m, ri.addr - 1, &got), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.ranges, 1);
	CHECK_EQ(info.requested_bytes, 3 * page + 7);
	CHECK_EQ(info.mapped_bytes, 4 * page);
	/* the address is taken in the client's allocator: a reservation at it
	 * is refused */
	{
		nvrm_va_params vp = { .bytes = page, .fixed = ri.addr };
		uint64_t va = 0;

		CHECK(nvrm_va_reserve(clients[0], &vp, &va) != NVRM_OK);
	}
	CHECK_EQ(nvrm_managed_free(m, ri.addr), NVRM_OK);
	CHECK(!is_mapped(ri.addr));
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.ranges, 0);
	CHECK_EQ(info.mapped_bytes, 0);
	/* the address comes back: the same one is picked again */
	got = alloc_range(m, page, 0, NULL);
	CHECK_EQ(got.addr, ri.addr);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	CHECK(!is_mapped(ri.addr));
	expect_clean();
	teardown();
}

static void
test_alloc_invalid(void)
{
	nvrm_managed *m;
	nvrm_managed_alloc_params p = { .bytes = 4096 };
	nvrm_managed_range_info ri = { 0 };
	uint64_t page = (uint64_t)getpagesize();
	int rc;

	setup(1);
	m = session(clients[0]);
	/* no GPU yet */
	alloc_range(m, 4096, 0, &rc);
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(m), "add a GPU") != NULL);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	CHECK_EQ(nvrm_managed_alloc(NULL, &p, &ri), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_alloc(m, NULL, &ri), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_alloc(m, &p, NULL), NVRM_E_INVAL);
	alloc_range(m, 0, 0, &rc);
	CHECK_EQ(rc, NVRM_E_INVAL);
	p.size = 5;
	CHECK_EQ(nvrm_managed_alloc(m, &p, &ri), NVRM_E_INVAL);
	p.size = 0;
	p.flags = 1;
	CHECK_EQ(nvrm_managed_alloc(m, &p, &ri), NVRM_E_INVAL);
	alloc_range(m, 4096, page + 1, &rc);	/* not a multiple of a page */
	CHECK_EQ(rc, NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_free(NULL, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_range_get(m, 0, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_info_get(m, NULL), NVRM_E_INVAL);
	{
		nvrm_managed_info bad = { .size = 3 };

		CHECK_EQ(nvrm_managed_info_get(m, &bad), NVRM_E_INVAL);
	}
	EXPECT_LOG(OP(NODE_OPEN), OP(INITIALIZE), OP(MM_BIND), OP(GPU_UUID),
	    OP(GPU_REGISTER), OP(VASPACE_REGISTER));
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

static void
test_alloc_overflow(void)
{
	nvrm_managed *m;
	uint64_t page = (uint64_t)getpagesize();
	int rc;

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	/* the rounding of the length overflows */
	alloc_range(m, UINT64_MAX, 0, &rc);
	CHECK_EQ(rc, NVRM_E_RANGE);
	alloc_range(m, UINT64_MAX - page + 2, 0, &rc);
	CHECK_EQ(rc, NVRM_E_RANGE);
	/* the address plus the length overflows */
	alloc_range(m, 2 * page, UINT64_MAX - page + 1, &rc);
	CHECK_EQ(rc, NVRM_E_RANGE);
	/* the length does not fit the VA space */
	alloc_range(m, 1ULL << 60, 0, &rc);
	CHECK_EQ(rc, NVRM_E_RANGE);
	CHECK(strstr(nvrm_managed_errmsg(m), "no common") != NULL);
	/* an address past the VA space of the GPU */
	alloc_range(m, page, clients[0]->va_end, &rc);
	CHECK_EQ(rc, NVRM_E_BUSY);
	EXPECT_LOG(OP(NODE_OPEN), OP(INITIALIZE), OP(MM_BIND), OP(GPU_UUID),
	    OP(GPU_REGISTER), OP(VASPACE_REGISTER));
	CHECK_EQ(ustats().maps, 0);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	teardown();
}

/* A range never replaces a mapping that is not its own. */
static void
test_alloc_collisions(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info a, b;
	uint64_t page = (uint64_t)getpagesize();
	volatile uint8_t *mine;
	nvrm_va_params vp;
	uint64_t va = 0;
	int rc;

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	/* the first candidate is taken by an unrelated mapping: the next
	 * free address is used and the mapping is left as it was */
	a = alloc_range(m, page, 0, NULL);
	CHECK_EQ(nvrm_managed_free(m, a.addr), NVRM_OK);
	mine = occupy(a.addr);
	if (mine == NULL) {
		printf("skip: %#jx is not free in this process\n",
		    (uintmax_t)a.addr);
	} else {
		mine[0] = 0x77;
		b = alloc_range(m, page, 0, NULL);
		CHECK(b.addr != a.addr);
		CHECK_EQ(mine[0], 0x77);
		/* a fixed address on the mapping is refused, untouched */
		strerror_leaves = EDOOFUS;
		alloc_range(m, page, a.addr, &rc);
		strerror_leaves = 0;
		CHECK(strstr(nvrm_managed_errmsg(m), strerror(ENOMEM)) != NULL ||
		    strstr(nvrm_managed_errmsg(m), strerror(EEXIST)) != NULL);
		CHECK_EQ(rc, NVRM_E_BUSY);
		CHECK_EQ(mine[0], 0x77);
		CHECK_EQ(nvrm_managed_free(m, b.addr), NVRM_OK);
		(void)munmap((void *)(uintptr_t)mine, (size_t)page);
	}
	/* a fixed address that the client's own reservation holds */
	vp = (nvrm_va_params){ .bytes = page };
	CHECK_EQ(nvrm_va_reserve(clients[0], &vp, &va), NVRM_OK);
	alloc_range(m, page, va, &rc);
	CHECK_EQ(rc, NVRM_E_BUSY);
	CHECK_EQ(nvrm_va_release(clients[0], va), NVRM_OK);
	/* a fixed address that is free works, and twice does not */
	a = alloc_range(m, page, va, NULL);
	CHECK_EQ(a.addr, va);
	alloc_range(m, page, va, &rc);
	CHECK_EQ(rc, NVRM_E_BUSY);
	CHECK_EQ(nvrm_managed_free(m, va), NVRM_OK);
	/* every candidate the CPU refuses: the search ends, and gives back
	 * every address it held */
	nvrm_fake_uvm_fail(OP(RANGE_MAP), 1, NVRM_FAKE_UVM_FAIL_BUSY |
	    NVRM_FAKE_UVM_FAIL_STICKY);
	alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_E_BUSY);
	CHECK(strstr(nvrm_managed_errmsg(m), "tries") != NULL);
	nvrm_fake_uvm_fail(OP(RANGE_MAP), 0, 0);
	/* the tried addresses were given back: the first free one is used */
	b = alloc_range(m, page, 0, NULL);
	CHECK(b.addr <= va + NVRM_MANAGED_TRIES * NVRM_MANAGED_HUGE_PAGE);
	CHECK_EQ(nvrm_managed_free(m, b.addr), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

static void
test_alloc_failures(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info a, b;
	uint64_t page = (uint64_t)getpagesize();
	int rc;

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	a = alloc_range(m, page, 0, NULL);
	CHECK_EQ(nvrm_managed_free(m, a.addr), NVRM_OK);
	/* the system call and the module's refusal, each: the address is
	 * given back and nothing stays mapped */
	nvrm_fake_uvm_fail(OP(RANGE_MAP), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_E_IO);
	nvrm_fake_uvm_fail(OP(RANGE_MAP), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_E_RM);
	CHECK_EQ(ustats().maps, 0);
	b = alloc_range(m, page, 0, NULL);
	CHECK_EQ(b.addr, a.addr);
	CHECK_EQ(nvrm_managed_free(m, b.addr), NVRM_OK);
	/* a mapping that is not at the offset it was asked for */
	nvrm_fake_uvm_map_skew(page);
	alloc_range(m, page, 0, &rc);
	CHECK_EQ(rc, NVRM_E_IO);
	CHECK(strstr(nvrm_managed_errmsg(m), "not at the offset") != NULL);
	nvrm_fake_uvm_map_skew(0);
	CHECK_EQ(ustats().maps, 0);
	b = alloc_range(m, page, 0, NULL);
	CHECK_EQ(b.addr, a.addr);
	CHECK_EQ(nvrm_managed_free(m, b.addr), NVRM_OK);
	/* the same with a fixed address */
	nvrm_fake_uvm_fail(OP(RANGE_MAP), 1, NVRM_FAKE_UVM_FAIL_STATUS);
	alloc_range(m, page, a.addr, &rc);
	CHECK_EQ(rc, NVRM_E_RM);
	b = alloc_range(m, page, a.addr, NULL);
	CHECK_EQ(b.addr, a.addr);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

static void
test_free_cases(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info a, got = { 0 };
	uint64_t page = (uint64_t)getpagesize();

	setup(1);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	a = alloc_range(m, 2 * page, 0, NULL);
	CHECK_EQ(nvrm_managed_free(m, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_free(m, a.addr + page), NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(m), "not the start") != NULL);
	/* a refused unmap keeps the range, and a retry frees it */
	nvrm_fake_uvm_fail(OP(RANGE_UNMAP), 1, NVRM_FAKE_UVM_FAIL_SYSCALL);
	CHECK_EQ(nvrm_managed_free(m, a.addr), NVRM_E_IO);
	CHECK_EQ(nvrm_managed_range_get(m, a.addr, &got), NVRM_OK);
	CHECK_EQ(nvrm_managed_free(m, a.addr), NVRM_OK);
	CHECK_EQ(nvrm_managed_free(m, a.addr), NVRM_E_INVAL);	/* twice */
	CHECK_EQ(nvrm_managed_range_get(m, a.addr, &got), NVRM_E_INVAL);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}

/* One range, the same address on every GPU. */
static void
test_multi_gpu(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info a;
	nvrm_managed_info info = { 0 };
	nvrm_va_params vp;
	uint64_t page = (uint64_t)getpagesize(), va = 0;
	int rc;

	setup(2);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	a = alloc_range(m, page, 0, NULL);
	/* the second GPU joins after the range exists: the range is taken in
	 * its allocator too */
	CHECK_EQ(add_gpu(m, clients[1], NULL), NVRM_OK);
	vp = (nvrm_va_params){ .bytes = page, .fixed = a.addr };
	CHECK(nvrm_va_reserve(clients[1], &vp, &va) != NVRM_OK);
	CHECK(nvrm_va_reserve(clients[0], &vp, &va) != NVRM_OK);
	CHECK_EQ(nvrm_managed_info_get(m, &info), NVRM_OK);
	CHECK_EQ(info.gpus, 2);
	/* a new range is in both */
	{
		nvrm_managed_range_info b = alloc_range(m, page, 0, NULL);

		CHECK(b.addr != a.addr);
		vp.fixed = b.addr;
		CHECK(nvrm_va_reserve(clients[1], &vp, &va) != NVRM_OK);
		CHECK_EQ(nvrm_managed_free(m, b.addr), NVRM_OK);
	}
	/* a GPU leaves: its allocator gets the address back, the other's does
	 * not */
	vp.fixed = a.addr;
	CHECK_EQ(nvrm_managed_gpu_remove(m, clients[1]), NVRM_OK);
	CHECK(clients[1]->managed == NULL);
	CHECK_EQ(nvrm_va_reserve(clients[1], &vp, &va), NVRM_OK);
	CHECK_EQ(nvrm_va_release(clients[1], va), NVRM_OK);
	/* a GPU whose allocator holds the range's address cannot join */
	CHECK_EQ(nvrm_va_reserve(clients[1], &vp, &va), NVRM_OK);
	rc = add_gpu(m, clients[1], NULL);
	CHECK_EQ(rc, NVRM_E_BUSY);
	CHECK(strstr(nvrm_managed_errmsg(m), "in use in the GPU") != NULL);
	CHECK_EQ(nvrm_va_release(clients[1], va), NVRM_OK);
	CHECK_EQ(add_gpu(m, clients[1], NULL), NVRM_OK);
	CHECK_EQ(nvrm_managed_gpu_remove(m, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_managed_errmsg(m), "live client") != NULL);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	/* both allocators have the range back */
	CHECK_EQ(nvrm_va_reserve(clients[0], &vp, &va), NVRM_OK);
	CHECK_EQ(nvrm_va_release(clients[0], va), NVRM_OK);
	CHECK_EQ(nvrm_va_reserve(clients[1], &vp, &va), NVRM_OK);
	CHECK_EQ(nvrm_va_release(clients[1], va), NVRM_OK);
	expect_clean();
	teardown();
}

/* Ordinary RM allocations next to the session: same behaviour before and
 * after, and the two never share an address. */
static void
test_coexist(void)
{
	nvrm_managed *m;
	nvrm_managed_range_info a;
	nvrm_client_stats before, after;
	nvrm_mem *mem = NULL;
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = 4096 };
	nvrm_va_params vp = { .bytes = 4096 };
	nvrm_gpu_map_params gp = { 0 };
	uint8_t in[9] = "ordinary", out[9];
	uint64_t va = 0;
	void *cpu = NULL;

	setup(1);
	before.size = after.size = sizeof(before);
	m = session(clients[0]);
	CHECK_EQ(add_gpu(m, clients[0], NULL), NVRM_OK);
	a = alloc_range(m, 8192, 0, NULL);
	CHECK_EQ(nvrm_client_stats_get(clients[0], &before), NVRM_OK);
	CHECK_EQ(nvrm_va_reserve(clients[0], &vp, &va), NVRM_OK);
	CHECK(va < a.addr || va >= a.addr + a.length);
	CHECK_EQ(nvrm_mem_alloc(clients[0], &mp, &mem), NVRM_OK);
	gp.va = va;
	CHECK_EQ(nvrm_mem_map_gpu(mem, &gp), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(mem, NVRM_CPU_READ | NVRM_CPU_WRITE, &cpu),
	    NVRM_OK);
	CHECK_EQ(nvrm_mem_write(mem, 0, in, sizeof(in)), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(mem, 0, out, sizeof(out)), NVRM_OK);
	CHECK(memcmp(in, out, sizeof(in)) == 0);
	CHECK_EQ(nvrm_mem_unmap_gpu(mem, va), NVRM_OK);
	nvrm_mem_free(mem);
	CHECK_EQ(nvrm_va_release(clients[0], va), NVRM_OK);
	CHECK_EQ(nvrm_client_stats_get(clients[0], &after), NVRM_OK);
	CHECK_EQ(after.live_mem, before.live_mem);
	CHECK_EQ(after.live_reservations, before.live_reservations);
	CHECK_EQ(after.live_gpu_maps, before.live_gpu_maps);
	/* the managed range is still there */
	CHECK_EQ(nvrm_managed_free(m, a.addr), NVRM_OK);
	CHECK_EQ(nvrm_managed_close(m, NULL, 0), NVRM_OK);
	expect_clean();
	teardown();
}
