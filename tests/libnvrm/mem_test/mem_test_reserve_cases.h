/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_reserve_cases.h - 3 test cases: reserve, alloc, register_user of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

static void
test_reserve(void)
{
	nvrm_client *cl;
	nvrm_va_params p;
	nvrm_vaspace_info vi = { sizeof(vi) };
	uint64_t va, va2, free0, limit;
	int n;

	setup("discrete", NULL);
	/* the addresses are the test's own, 4 KiB apart: a part whose granule is that */
	nvrm_fake_inject_va_granule(4096);
	cl = open_client(0, 0, 0);
	nvrm_vaspace_info_get(cl, &vi);
	free0 = vi.free_bytes;
	va = reserve(cl, 1 * MiB, 0, 0);
	CHECK(va != 0 && (va & 4095) == 0);
	nvrm_vaspace_info_get(cl, &vi);
	CHECK_EQ(vi.free_bytes, free0 - 1 * MiB);
	/* alignment and fixed placement */
	p = (nvrm_va_params){ 0, 0, 64 * KiB, 2 * MiB, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va2), NVRM_OK);
	CHECK_EQ(va2 % (2 * MiB), 0);
	p = (nvrm_va_params){ sizeof(p), NVRM_VA_SPARSE, 64 * KiB, 0, va2 + 4 * MiB };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	CHECK_EQ(va, va2 + 4 * MiB);
	/* the same fixed range again */
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "no free range of 0x10000 bytes at the fixed address") != NULL);
	/* argument errors, each with its message */
	p = (nvrm_va_params){ 7, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "nvrm_va_params.size must be 0 or sizeof(nvrm_va_params)") != NULL);
	/* the structure of NVRM_2.4, without the limit, is served */
	p = (nvrm_va_params){ .size = NVRM_VA_PARAMS_SIZE_2_4, .bytes = 4096 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	/* the limit of the client: an answer for a use, a refusal of no place to put it */
	CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_PUSHBUFFER, &limit), NVRM_OK);
	CHECK(limit != 0);
	CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_PUSHBUFFER, NULL), NVRM_E_INVAL);
	CHECK_EQ(nvrm_client_va_limit(NULL, NVRM_VA_USE_PUSHBUFFER, &limit), NVRM_E_INVAL);
	p = (nvrm_va_params){ 0, 0x8, 4096, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	p = (nvrm_va_params){ 0, 0, 4096, 3, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	p = (nvrm_va_params){ 0, 0, 4096, 2048, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	p = (nvrm_va_params){ 0, 0, 0, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	p = (nvrm_va_params){ 0, 0, 5000, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	p = (nvrm_va_params){ 0, 0, 4096, 65536, 0x10000 + 4096 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_INVAL);
	/* more than the whole space (57 bits on the discrete profile) */
	p = (nvrm_va_params){ 0, 0, 1ULL << 58, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_RANGE);
	/* releasing */
	CHECK_EQ(nvrm_va_release(cl, 0x12345000), NVRM_E_INVAL);
	CHECK_EQ(nvrm_va_release(cl, va2 + 4 * MiB), NVRM_OK);
	CHECK_EQ(nvrm_va_release(cl, va2 + 4 * MiB), NVRM_E_INVAL);
	CHECK_EQ(nvrm_va_release(cl, va2), NVRM_OK);
	/* what was released can be reserved again at the same place */
	p = (nvrm_va_params){ 0, 0, 64 * KiB, 0, va2 };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	CHECK_EQ(va, va2);
	/* injected backend failure and allocation failures leave the VA space as it was */
	nvrm_vaspace_info_get(cl, &vi);
	free0 = vi.free_bytes;
	p = (nvrm_va_params){ 0, 0, 1 * MiB, 0, 0 };
	nvrm_fake_mem_fail(NVRM_FAKE_OP_VA_RESERVE, 1);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_RM);
	nvrm_vaspace_info_get(cl, &vi);
	CHECK_EQ(vi.free_bytes, free0);
	for (n = 1; n < 10; n++) {
		fail_calloc_at(n);
		if (nvrm_va_reserve(cl, &p, &va) == NVRM_OK) {
			fail_calloc_at(0);
			nvrm_va_release(cl, va);
			break;
		}
		fail_calloc_at(0);
		nvrm_vaspace_info_get(cl, &vi);
		CHECK_EQ(vi.free_bytes, free0);
	}
	CHECK(n > 1 && n < 10);
	/* the allocator itself refuses to give a node (the split of a fixed one) */
	p = (nvrm_va_params){ 0, 0, 4096, 0, va2 + 1 * MiB };
	fail_calloc_at(1);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_NOMEM);
	fail_calloc_at(0);
	test_reserve_release_oom(cl, va2);
	nvrm_client_close(cl);
	expect_clean("reserve");
	teardown();
}

/* ---- memory objects ------------------------------------------------------ */

static void
test_alloc_discrete(void)
{
	nvrm_client *cl;
	nvrm_mem *m, *m2;
	nvrm_mem_params p;
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_client_stats st = { sizeof(st) };
	int n;

	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	/* VRAM on a card with video memory is video memory, write-combined */
	m = alloc_mem(cl, NVRM_MEM_VRAM, 5000, 0);
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	CHECK_EQ(mi.kind, NVRM_MEM_VRAM);
	CHECK_EQ(mi.place, NVRM_PLACE_VIDMEM);
	CHECK_EQ(mi.cpu_attr, NVRM_ATTR_WC);
	CHECK_EQ(mi.bytes, 8192);		/* rounded up to 4 KiB */
	CHECK_EQ(mi.page_size, 4096);
	CHECK_EQ(mi.cpu_mapped, 0);
	CHECK_EQ(mi.gpu_maps, 0);
	mi.size = 2;
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_E_INVAL);
	mi.size = sizeof(mi);
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 1 * MiB, 64 * KiB);
	CHECK_EQ(nvrm_mem_info_get(m2, &mi), NVRM_OK);
	CHECK_EQ(mi.place, NVRM_PLACE_SYSMEM);
	CHECK_EQ(mi.cpu_attr, NVRM_ATTR_CACHED);
	CHECK_EQ(mi.page_size, 64 * KiB);
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, 2);
	CHECK_EQ(st.live_bytes, 8192 + 1 * MiB);
	CHECK_EQ(st.allocs, 2);
	nvrm_mem_free(m);
	nvrm_mem_free(m2);
	stats_get(cl, &st);
	CHECK(st.live_mem == 0 && st.live_bytes == 0 && st.frees == 2);
	/* a 2 MiB page object is rounded to it and aligned to it */
	m = alloc_mem(cl, NVRM_MEM_VRAM, 100, 2 * MiB);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.bytes, 2 * MiB);
	CHECK_EQ(mi.page_size, 2 * MiB);
	nvrm_mem_free(m);
	p = (nvrm_mem_params){ 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 1 * MiB, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_OK);
	nvrm_mem_free(m);

	/* refusals */
	m = NULL;
	p = (nvrm_mem_params){ 3, NVRM_MEM_VRAM, 0, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	p = (nvrm_mem_params){ 0, NVRM_MEM_USER, 0, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	p = (nvrm_mem_params){ 0, 0, 0, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 1, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 1, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 0, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 4096, 3, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 4096, 0, 8192 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "page size") != NULL);
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, UINT64_MAX - 100, 0, 2 * MiB };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "too large") != NULL);
	/* the card's video memory runs out (the 16 GiB of the profile) */
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 17ULL * 1024 * MiB, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_NOMEM);
	CHECK(strstr(nvrm_client_errmsg(cl), "video memory") != NULL);
	p = (nvrm_mem_params){ 0, NVRM_MEM_SYSMEM, 0, 0, 300 * MiB, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_NOMEM);
	CHECK(strstr(nvrm_client_errmsg(cl), "system memory") != NULL);
	/* an injected failure and every allocation failure leave nothing live */
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 4096, 0, 0 };
	nvrm_fake_mem_fail(NVRM_FAKE_OP_ALLOC, 1);
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_RM);
	for (n = 1; n < 10; n++) {
		fail_calloc_at(n);
		if (nvrm_mem_alloc(cl, &p, &m) == NVRM_OK) {
			fail_calloc_at(0);
			nvrm_mem_free(m);
			break;
		}
		fail_calloc_at(0);
		stats_get(cl, &st);
		CHECK_EQ(st.live_mem, 0);
		CHECK_EQ(bstats().objects, 0);
	}
	CHECK(n > 2 && n < 10);
	nvrm_client_close(cl);
	teardown();
}

static void
test_alloc_other_device_profiles(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_mem_params p;
	nvrm_mem_info mi = { sizeof(mi) };

	/* a card with no video memory (unified): VRAM is system memory */
	setup("unified", "amd64");
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 4096, 0);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.kind, NVRM_MEM_VRAM);
	CHECK_EQ(mi.place, NVRM_PLACE_SYSMEM);
	CHECK_EQ(mi.cpu_attr, NVRM_ATTR_CACHED);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();

	/* a GPU the chip family table does not know: only 4 KiB pages */
	setup("unknown", "amd64");
	cl = open_client(0, 0, 0);
	p = (nvrm_mem_params){ 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 64 * KiB };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	p.page_size = 4096;
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_OK);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();

	/* a GPU whose video memory size is not reported: VRAM is tried as video memory,
	 * and the fake has none to give */
	setup("sparse", "amd64");
	cl = open_client(0, 0, 0);
	p = (nvrm_mem_params){ 0, NVRM_MEM_VRAM, 0, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_NOMEM);
	nvrm_client_close(cl);
	teardown();
	expect_clean("alloc");
}

static void
test_alloc(void)
{

	test_alloc_discrete();
	test_alloc_other_device_profiles();
}

static void
test_register_user(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_gpu_map_params gp;
	long pg = sysconf(_SC_PAGESIZE);
	char *buf = mmap(NULL, 4 * pg, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0);
	uint8_t got[16];
	void *addr;
	uint64_t va;
	int n;

	setup("discrete", NULL);
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	CHECK_EQ(nvrm_mem_register_user(cl, buf, 4 * pg, &m), NVRM_OK);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.kind, NVRM_MEM_USER);
	CHECK_EQ(mi.place, NVRM_PLACE_SYSMEM);
	CHECK_EQ(mi.bytes, 4 * pg);
	/* the GPU sees the caller's pages through a mapping */
	va = reserve(cl, 1 * MiB, 0, 0);
	gp = (nvrm_gpu_map_params){ 0, 0, va, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_OK);
	memset(buf + 100, 0x5a, 16);
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 100, got, 16, 0), 0);
	CHECK_EQ(got[0], 0x5a);
	memset(got, 0x77, 16);
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 200, got, 16, 1), 0);
	CHECK_EQ((uint8_t)buf[200], 0x77);
	/* the caller already has the pages: no CPU mapping, no export */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_export_fd(m, &n), NVRM_E_INVAL);
	nvrm_mem_free(m);
	/* refusals and failures */
	CHECK_EQ(nvrm_mem_register_user(cl, buf + 1, pg, &m), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_register_user(cl, buf, pg + 1, &m), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_register_user(cl, buf, 0, &m), NVRM_E_INVAL);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_REGISTER, 1);
	CHECK_EQ(nvrm_mem_register_user(cl, buf, pg, &m), NVRM_E_RM);
	for (n = 1; n < 10; n++) {
		fail_calloc_at(n);
		if (nvrm_mem_register_user(cl, buf, pg, &m) == NVRM_OK) {
			fail_calloc_at(0);
			nvrm_mem_free(m);
			break;
		}
		fail_calloc_at(0);
		CHECK_EQ(bstats().objects, 0);
	}
	CHECK(n > 1 && n < 10);
	nvrm_client_close(cl);
	munmap(buf, 4 * pg);
	teardown();
	expect_clean("register");
}
