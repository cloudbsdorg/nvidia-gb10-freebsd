/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_errmsg_cases.h - 8 test cases: errmsg_threads, map_cpu_at_params, fixed_busy, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

static void *
mline_a_thread(void *arg)
{
	mline_arg *a = arg;
	nvrm_mem_params bad = { .kind = 99, .bytes = 4096 };
	nvrm_mem *m = NULL;

	CHECK_EQ(nvrm_mem_alloc(a->cl, &bad, &m), NVRM_E_INVAL);
	a->seen = nvrm_client_errmsg(a->cl);
	snprintf(a->first, sizeof(a->first), "%s", a->seen);
	(void)pthread_barrier_wait(a->bar);	/* A has read */
	(void)pthread_barrier_wait(a->bar);	/* B has succeeded and read */
	CHECK_STR(a->seen, a->first);	/* B did not touch A's copy */
	CHECK_STR(nvrm_client_errmsg(a->cl), "");	/* a new read is the latest call's */
	return (NULL);
}

static void
test_errmsg_threads(void)
{
	nvrm_client *cl;
	pthread_barrier_t bar;
	pthread_t ta;
	mline_arg a;
	nvrm_mem *m;
	const char *mb;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	CHECK_EQ(pthread_barrier_init(&bar, NULL, 2), 0);
	a = (mline_arg){ .cl = cl, .bar = &bar };
	CHECK_EQ(pthread_create(&ta, NULL, mline_a_thread, &a), 0);
	(void)pthread_barrier_wait(&bar);
	CHECK(strstr(a.first, "the kind is not VRAM or SYSMEM") != NULL);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	mb = nvrm_client_errmsg(cl);
	CHECK_STR(mb, "");		/* the most recent call succeeded */
	CHECK(mb != a.seen);		/* two threads, two buffers */
	(void)pthread_barrier_wait(&bar);
	CHECK_EQ(pthread_join(ta, NULL), 0);
	nvrm_mem_free(m);
	CHECK_EQ(pthread_barrier_destroy(&bar), 0);
	nvrm_client_close(cl);
	teardown();
}

/*
 * The extended mapping calls: a CPU mapping at a chosen address, a second
 * mapping of an object, the overmap of a client mapping and the unmap of a
 * range of GPU addresses.
 */

/*
 * The parameters of the CPU mapping call are checked, a mapping is made at
 * a fixed address of the caller's own and the mapping made by the call is
 * unmapped again by its address.  The mapping at the fixed address is left
 * mapped: the caller needs it.
 */
static void *
test_map_cpu_at_params(nvrm_client *cl, nvrm_mem *m)
{
	nvrm_cpu_map_params mp = { sizeof(mp) };
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_client_stats st = { sizeof(st) };
	void *addr, *area, *fixed;

	/* the parameters of the call are checked */
	mp.size = 1;
	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &fixed), NVRM_E_INVAL);
	mp.size = sizeof(mp);
	mp.reserved[0] = 1;
	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &fixed), NVRM_E_INVAL);
	mp.reserved[0] = 0;
	mp.prot = NVRM_CPU_READ | NVRM_CPU_WRITE;
	/* a fixed address that is not a multiple of the page size */
	mp.fixed = 0x1001;
	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &fixed), NVRM_E_INVAL);
	/* a fixed address that is already mapped */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &addr),
	    NVRM_OK);
	mp.fixed = (uint64_t)(uintptr_t)addr & ~(uint64_t)4095;
	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &fixed), NVRM_E_BUSY);
	/* the message says what the caller can do about it */
	CHECK(strstr(nvrm_client_errmsg(cl), "overlaps") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "choose") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "fixed = 0") != NULL);
	/* an address above the user address space is refused by the kernel for
	 * another reason than an occupied range: not BUSY */
	mp.fixed = 1ULL << 62;
	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &fixed), NVRM_E_IO);
	CHECK(strstr(nvrm_client_errmsg(cl), "mmap failed") != NULL);
	mp.fixed = (uint64_t)(uintptr_t)addr & ~(uint64_t)4095;
	/* the mapping that is there is untouched */
	memset(addr, 0x5a, 4096);
	CHECK_EQ(((unsigned char *)addr)[0], 0x5a);

	/* a mapping at a fixed address of its own */
	area = mmap(NULL, 8192, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 8192);
	mp.fixed = (uint64_t)(uintptr_t)area;
	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &fixed), NVRM_OK);
	CHECK_EQ((uint64_t)(uintptr_t)fixed, mp.fixed);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mappings, 2);
	stats_get(cl, &st);
	CHECK_EQ(st.live_cpu_maps, 2);

	/* the unmap of one mapping, by its address */
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, (uint64_t)(uintptr_t)addr), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, (uint64_t)(uintptr_t)addr),
	    NVRM_E_INVAL);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mappings, 1);
	stats_get(cl, &st);
	CHECK_EQ(st.live_cpu_maps, 1);
	return (fixed);
}

/*
 * A fixed address never replaces another mapping.  The range is refused
 * with NVRM_E_BUSY, the mapping that is there keeps its bytes, and the
 * message says what the caller can do about it.
 */
static void
test_fixed_busy(nvrm_client *cl)
{
	nvrm_cpu_map_params mp = { sizeof(mp) };
	nvrm_mem *m;
	uint64_t page = (uint64_t)sysconf(_SC_PAGESIZE);
	void *area, *addr;

	/* two pages of the caller's own */
	area = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 2 * page);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 2 * page, 0);

	/* only the second page of the range is taken */
	mp.prot = NVRM_CPU_READ | NVRM_CPU_WRITE;
	mp.fixed = (uint64_t)(uintptr_t)area;
	CHECK(mmap((void *)(uintptr_t)((char *)area + page), page,
	    PROT_READ | PROT_WRITE, MAP_FIXED | MAP_ANONYMOUS, -1, 0) !=
	    MAP_FAILED);
	memset((void *)(uintptr_t)((char *)area + page), 0x5a, page);

	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &addr), NVRM_E_BUSY);
	CHECK(strstr(nvrm_client_errmsg(cl), "overlaps") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "choose") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "fixed = 0") != NULL);
	/* the page that was there is untouched */
	CHECK_EQ(((unsigned char *)(uintptr_t)((char *)area + page))[0], 0x5a);
	munmap((void *)(uintptr_t)((char *)area + page), page);
	nvrm_mem_free(m);
}

/*
 * The backend maps a fixed address atomically: the kernel refuses an
 * occupied range instead of replacing what is there.  This is what keeps
 * two clients from taking the same address.
 */
static void
test_fixed_atomic(nvrm_client *cl)
{
	nvrm_client *cl2;
	nvrm_mem *m, *m2;
	nvrm_cpu_map_params mp = { sizeof(mp) };
	uint64_t cookie = 0;
	char err[160];
	void *area, *addr, *addr2;
	int fd;

	area = mmap(NULL, 8192, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 8192);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 8192, 0);
	mp.prot = NVRM_CPU_READ | NVRM_CPU_WRITE;
	mp.fixed = (uint64_t)(uintptr_t)area;
	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &addr), NVRM_OK);
	memset(addr, 0x5a, 8192);

	/* the backend itself refuses an occupied range */
	cl2 = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	m2 = alloc_mem(cl2, NVRM_MEM_SYSMEM, 8192, 0);
	CHECK_EQ(cl2->mops->desc_open(cl2->bc, NVRM_DESC_MAP, &fd, err,
	    sizeof(err)), NVRM_OK);
	CHECK_EQ(cl2->mops->map_cpu(m2->b, fd,
	    NVRM_CPU_READ | NVRM_CPU_WRITE, mp.fixed, &addr2, &cookie, err,
	    sizeof(err)), NVRM_E_BUSY);
	close(fd);
	/* the mapping that is there keeps its bytes */
	CHECK_EQ(((unsigned char *)addr)[0], 0x5a);
	CHECK_EQ(((unsigned char *)addr)[8191], 0x5a);
	nvrm_mem_free(m2);
	nvrm_client_close(cl2);
	nvrm_mem_free(m);
}

/* The overmap of a client mapping: the range stays mapped and reads as
 * zeros. */
static void
test_overmap_cpu(nvrm_client *cl, nvrm_mem *m, void *fixed)
{
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_client_stats st = { sizeof(st) };
	uint8_t buf[4096];
	char vec[64];
	size_t i;

	CHECK_EQ(nvrm_mem_overmap_cpu(m, (uint64_t)(uintptr_t)fixed, 1),
	    NVRM_E_INVAL);		/* not the range of the mapping */
	/* the exact boundary: the length of the mapping less one and plus
	 * one are refused too, and the refusal leaves the mapping alone (the
	 * driver forgets a mapping whole: no part of one is replaced) */
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	CHECK(mi.bytes > 1);
	CHECK_EQ(nvrm_mem_overmap_cpu(m, (uint64_t)(uintptr_t)fixed,
	    mi.bytes - 1), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_overmap_cpu(m, (uint64_t)(uintptr_t)fixed,
	    mi.bytes + 1), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	CHECK_EQ(mi.cpu_mappings, 1);
	CHECK_EQ(nvrm_mem_overmap_cpu(m, 0x1234, 0), NVRM_E_INVAL);
	/* the range holds a pattern before the overmap */
	memset(fixed, 0x5a, sizeof(buf));
	/* the exact length of the mapping (the whole object here) is taken */
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	CHECK_EQ(nvrm_mem_overmap_cpu(m, (uint64_t)(uintptr_t)fixed, mi.bytes),
	    NVRM_OK);
	/* and zeros after it: the range was replaced, not left alone */
	for (i = 0; i < sizeof(buf); i++)
		if (((uint8_t *)fixed)[i] != 0)
			break;
	CHECK_EQ(i, sizeof(buf));
	/* and the range is usable */
	memset(fixed, 0x3c, sizeof(buf));
	CHECK_EQ(((uint8_t *)fixed)[0], 0x3c);
	CHECK_EQ(((uint8_t *)fixed)[sizeof(buf) - 1], 0x3c);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mappings, 0);
	stats_get(cl, &st);
	CHECK_EQ(st.live_cpu_maps, 0);
	/* the range is still mapped: it is the caller's now */
	CHECK(mincore(fixed, sizeof(buf), vec) == 0);
	munmap(fixed, 8192);
}

/* A refused overmap leaves the mapping alone. */
static void
test_overmap_cpu_fail(nvrm_client *cl, nvrm_mem *m)
{
	nvrm_mem_info mi = { sizeof(mi) };
	void *addr;

	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_OK);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_OVERMAP_CPU, 1);
	CHECK_EQ(nvrm_mem_overmap_cpu(m, (uint64_t)(uintptr_t)addr, 0),
	    NVRM_E_RM);
	nvrm_fake_mem_fail_clear();
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mappings, 1);
	/* the fake refuses an overmap it cannot make */
	{
		char err[128];
		int replaced = 0;

		nvrm_cmap_info ci = { .fd = -1, .prot = NVRM_CPU_READ,
		    .length = 4096 };

		CHECK_EQ(cl->mops->overmap_cpu(m->b, &ci, (void *)0x1001,
		    &replaced, err, sizeof(err)), NVRM_E_IO);
		CHECK_EQ(replaced, 0);
	}
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
}

/*
 * An overmap that replaces the range and then fails: the range is not the
 * object's any more, so the record of the mapping goes with it.  A later
 * unmap must not take the caller's memory away.
 */
static void
test_overmap_cpu_replaced(nvrm_client *cl, nvrm_mem *m)
{
	nvrm_mem_info mi = { sizeof(mi) };
	char vec[64];
	void *addr;

	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &addr),
	    NVRM_OK);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_OVERMAP_CPU_REFUSED, 1);
	CHECK_EQ(nvrm_mem_overmap_cpu(m, (uint64_t)(uintptr_t)addr, 0),
	    NVRM_E_RM);
	nvrm_fake_mem_fail_clear();
	/* the record of the mapping is gone: the range is the caller's */
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mappings, 0);
	/* and the range is still mapped, with anonymous memory in it */
	CHECK(mincore(addr, 4096, vec) == 0);
	CHECK_EQ(((unsigned char *)addr)[0], 0);
	munmap(addr, 4096);
}

/* The unmap of a range of GPU addresses. */
static void
test_unmap_gpu_range(nvrm_client *cl)
{
	nvrm_client_stats st = { sizeof(st) };
	nvrm_mem *m2;
	uint64_t va, va2;

	va = reserve(cl, 1 * MiB, 0, 0);
	va2 = reserve(cl, 1 * MiB, 0, 0);
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(map_gpu(m2, va, 0, 0, 0), NVRM_OK);
	CHECK_EQ(map_gpu(m2, va2, 0, 0, 0), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 2);
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, va, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, UINT64_MAX, 2), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, va, 4096), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 1);
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, va2, 4096), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 0);

	/* a mapping that lies below the range is left alone */
	CHECK_EQ(map_gpu(m2, va, 0, 0, 0), NVRM_OK);
	CHECK_EQ(map_gpu(m2, va2, 0, 0, 0), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, va2 + 4096, 4096), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 2);
	/* a refused unmap stops the call and says so */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_UNMAP_GPU, 1);
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, va, 4096), NVRM_E_RM);
	nvrm_fake_mem_fail_clear();
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 2);
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, va, 4096), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 1);
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, va2, 4096), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 0);
}
