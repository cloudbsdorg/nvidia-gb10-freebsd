/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_mem_test_chan_cases_3.h - 10 test cases: chan_two_channels, chan_lazy, chan_two_clients, ... of rm_mem_test.  Included by rm_mem_test.c, in order; not a file of its own.
 */

static void
test_chan_two_channels(void)
{
	nvrm_client *cl;
	nvrm_chan *ch, *ch2;
	int after1, fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	after1 = live_in_session(fd);
	/* the second channel of a client: the client keeps its own objects */
	ch2 = make_chan(cl, NVRM_ENG_COMPUTE);
	CHECK(ch != NULL && ch2 != NULL);
	CHECK_EQ(count_class(CLS_USERMODE), 1);
	/* the second channel adds the ring, its VA reservation, the two
	 * pages, the group, the channel and the engine */
	CHECK_EQ(live_in_session(fd), after1 + 7);
	/* a failing second create leaves the client's own objects alone
	 * (the class list is cached, so the token is its first control) */
	M.fail_ctl_n = sess_nctl(fd) + 1;
	CHECK(nvrm_chan_create(cl, &p_compute, &ch2) != NVRM_OK);
	M.fail_ctl_n = 0;
	CHECK_EQ(count_class(CLS_USERMODE), 1);
	CHECK_EQ(live_in_session(fd), after1 + 7);
	nvrm_chan_destroy(ch);
	nvrm_chan_destroy(ch2);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan two channels");
}

static void
test_chan_lazy(void)
{
	nvrm_client *cl;

	up();
	/* a client that never creates a channel has no usermode object */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(count_class(CLS_USERMODE), 0);
	nvrm_client_close(cl);
	CHECK_EQ(count_class(CLS_USERMODE), 0);
	down("chan lazy");
}

static void
test_chan_two_clients(void)
{
	nvrm_client *cl, *cl2;
	nvrm_chan *ch, *ch2;
	int fd, fd2;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	cl2 = client(NVRM_OPEN_ALLOW_MAP);
	fd2 = M.session_fd;
	ch2 = make_chan(cl2, NVRM_ENG_COMPUTE);
	/* each client has a subdevice and a usermode object of its own */
	CHECK_EQ(count_class(CLS_USERMODE), 2);
	CHECK(fd != fd2);
	CHECK(M.um_h != 0);
	nvrm_chan_destroy(ch);
	nvrm_chan_destroy(ch2);
	nvrm_client_close(cl);
	nvrm_client_close(cl2);
	CHECK_EQ(count_class(CLS_USERMODE), 2);
	down("chan two clients");
}

static void test_extended_mem(void);

#define RM_MEM_TESTS(X, N)						\
	X("open", test_open) \
	X("open-fail", test_va_granule) \
	X("open-fail", test_open_failures) \
	X("reserve", test_reserve) \
	X("reserve", test_reserve_placed) \
	X("reserve", test_reserve_below_limit) \
	X("alloc", test_alloc) \
	X("alloc-page", test_alloc_page_writeback) \
	X("alloc-page-query", test_alloc_page_query) \
	X("alloc-sysmem", test_alloc_sysmem) \
	X("map-gpu", test_map_gpu) \
	X("map-cpu", test_map_cpu) \
	X("map-cpu-kind", test_map_cpu_kind) \
	X("extended-mem", test_extended_mem) \
	X("share", test_share) \
	X("chan", test_chan_create) \
	X("chan", test_chan_params) \
	X("chan", test_chan_copy) \
	X("chan", test_chan_engines) \
	X("chan", test_chan_submit) \
	X("chan", test_chan_token) \
	X("chan", test_chan_wait) \
	X("chan", test_chan_error) \
	X("chan info32", test_chan_error_info32) \
	X("chan poll", test_poll_schedule) \
	X("chan", test_chan_class) \
	X("chan", test_chan_class_long) \
	X("chan", test_chan_class_over) \
	X("chan", test_chan_alloc_fail) \
	X("chan", test_chan_ctl_fail) \
	X("chan", test_chan_map_fail) \
	X("chan", test_chan_subdevice_kept) \
	X("chan", test_chan_free_refused) \
	X("chan", test_chan_free_failures) \
	X("chan", test_chan_no_memory) \
	X("chan", test_chan_two_channels) \
	X("chan", test_chan_lazy) \
	X("chan", test_chan_two_clients) \
	X("fork", test_fork_child)

T_TABLE(tests, RM_MEM_TESTS);


/* The page kind of the object reaches the RM. */
static void
test_extended_mem_page_kind(nvrm_client *cl, nvrm_mem_params *p)
{
	static const struct {
		uint32_t	pte_kind;
		uint32_t	format;
	} kinds[] = {
		{ NVRM_PTE_KIND_DEFAULT, NVOS32_ATTR_FORMAT_PITCH },
		{ NVRM_PTE_KIND_PITCH, NVOS32_ATTR_FORMAT_PITCH },
		{ NVRM_PTE_KIND_BLOCK_LINEAR, NVOS32_ATTR_FORMAT_BLOCK_LINEAR },
		{ NVRM_PTE_KIND_SWIZZLED, NVOS32_ATTR_FORMAT_SWIZZLED },
	};
	unsigned i;

	for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
		nvrm_mem *m;

		p->pte_kind = kinds[i].pte_kind;
		CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
		CHECK_EQ(DRF_VAL(OS32, _ATTR, _FORMAT, M.last_alloc.attr),
		    kinds[i].format);
		nvrm_mem_free(m);
	}
	p->pte_kind = NVRM_PTE_KIND_DEFAULT;
}

/* The compression of the object reaches the RM.  The last object stays: the
 * handle of it is checked by the caller. */
static void
test_extended_mem_compress(nvrm_client *cl, nvrm_mem_params *p, nvrm_mem **last)
{
	static const struct {
		uint32_t	compress;
		uint32_t	compr;
	} compressions[] = {
		{ NVRM_COMPRESS_NONE, NVOS32_ATTR_COMPR_NONE },
		{ NVRM_COMPRESS_REQUIRED, NVOS32_ATTR_COMPR_REQUIRED },
		{ NVRM_COMPRESS_ANY, NVOS32_ATTR_COMPR_ANY },
	};
	unsigned i, n = sizeof(compressions) / sizeof(compressions[0]);

	for (i = 0; i < n; i++) {
		nvrm_mem *m;

		p->compress = compressions[i].compress;
		CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
		CHECK_EQ(DRF_VAL(OS32, _ATTR, _COMPR, M.last_alloc.attr),
		    compressions[i].compr);
		if (i + 1 < n)
			nvrm_mem_free(m);
		else
			*last = m;
	}
}

/* A CPU mapping at a fixed address, and the overmap of a client mapping. */
static void
test_extended_mem_overmap(nvrm_client *cl, nvrm_mem_params *p,
    nvrm_cpu_map_params *mp)
{
	nvrm_mem *m;
	void *area, *a;

	area = mmap(NULL, 64 * 1024, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 64 * 1024);
	mp->prot = NVRM_CPU_READ | NVRM_CPU_WRITE;
	mp->fixed = (uint64_t)(uintptr_t)area;
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu_at(m, mp, &a), NVRM_OK);
	CHECK_EQ((uint64_t)(uintptr_t)a, mp->fixed);
	CHECK_EQ(M.nmapmem, 1);

	/* the overmap: the range stays mapped and the RM forgets the mapping */
	CHECK_EQ(nvrm_mem_overmap_cpu(m, mp->fixed, 0), NVRM_OK);
	CHECK_EQ(M.nunmapmem, 1);
	memset(a, 0x5a, 16);
	CHECK_EQ(((unsigned char *)a)[0], 0x5a);
	nvrm_mem_free(m);
}

/*
 * The overmap the driver refuses: the range is what it was, and the record
 * of the mapping stays.  The refusal is an ioctl that fails, or an ioctl
 * that answers with a status.
 */
static void
test_extended_mem_overmap_refused(nvrm_client *cl, nvrm_mem_params *p,
    nvrm_cpu_map_params *mp, int by_status)
{
	nvrm_mem *m;
	void *area, *a;

	area = mmap(NULL, 64 * 1024, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 64 * 1024);
	mp->fixed = (uint64_t)(uintptr_t)area;
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu_at(m, mp, &a), NVRM_OK);
	memset(a, 0x5a, 16);
	if (by_status) {
		M.status_nr = NV_ESC_RM_UNMAP_MEMORY;
		M.status_val = NV_ERR_INVALID_OBJECT;
		CHECK_EQ(nvrm_mem_overmap_cpu(m, mp->fixed, 0), NVRM_E_RM);
		M.status_nr = 0;
	} else {
		M.fail_nr = NV_ESC_RM_UNMAP_MEMORY;
		CHECK_EQ(nvrm_mem_overmap_cpu(m, mp->fixed, 0), NVRM_E_IO);
		M.fail_nr = 0;
	}
	/* the original mapping is back: the bytes of the object are there */
	CHECK_EQ(((unsigned char *)a)[0], 0x5a);
	/* and the record of the mapping stays: the range is the object's */
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, mp->fixed), NVRM_OK);
	nvrm_mem_free(m);
}

/* The overmap the backend cannot make, and the one it cannot undo. */
static void
test_extended_mem_overmap_backend(nvrm_client *cl, nvrm_mem_params *p)
{
	char err[160];
	int replaced = 0;
	void *scratch;
	nvrm_mem *m;

	/* the anonymous mapping cannot be made */
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	{
		nvrm_cmap_info ci = { .fd = -1, .prot = NVRM_CPU_READ,
		    .length = 4096 };

		CHECK_EQ(cl->mops->overmap_cpu(m->b, &ci, (void *)0x1001,
		    &replaced, err, sizeof(err)), NVRM_E_IO);
	}
	CHECK_EQ(replaced, 0);
	nvrm_mem_free(m);

	/* the driver refuses and the original mapping cannot be put back:
	 * the range holds memory that is not the object's any more */
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	scratch = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(scratch != MAP_FAILED);
	munmap(scratch, 4096);
	{
		nvrm_cmap_info ci = { .fd = 999, .prot = NVRM_CPU_READ,
		    .length = 4096 };

		M.fail_nr = NV_ESC_RM_UNMAP_MEMORY;
		CHECK_EQ(cl->mops->overmap_cpu(m->b, &ci, scratch,
		    &replaced, err, sizeof(err)), NVRM_E_IO);
		M.fail_nr = 0;
	}
	CHECK_EQ(replaced, 1);
	munmap(scratch, 4096);
	nvrm_mem_free(m);
}

/* A mapping that may only be read, and one that may only be written: the
 * original mapping that is put back has the same protection. */
static void
test_extended_mem_protection(nvrm_client *cl, nvrm_mem_params *p,
    nvrm_cpu_map_params *mp)
{
	static const unsigned prots[] = { NVRM_CPU_READ, NVRM_CPU_WRITE };
	unsigned i;

	for (i = 0; i < 2; i++) {
		nvrm_mem *m;
		void *area, *a;

		area = mmap(NULL, 64 * 1024, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		CHECK(area != MAP_FAILED);
		munmap(area, 64 * 1024);
		mp->fixed = (uint64_t)(uintptr_t)area;
		mp->prot = prots[i];
		CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
		CHECK_EQ(nvrm_mem_map_cpu_at(m, mp, &a), NVRM_OK);
		M.fail_nr = NV_ESC_RM_UNMAP_MEMORY;
		CHECK_EQ(nvrm_mem_overmap_cpu(m, mp->fixed, 0), NVRM_E_IO);
		M.fail_nr = 0;
		CHECK_EQ(nvrm_mem_unmap_cpu_at(m, mp->fixed), NVRM_OK);
		nvrm_mem_free(m);
	}
	mp->prot = NVRM_CPU_READ | NVRM_CPU_WRITE;
}

/* A fixed address that is taken is refused: the mapping that is there is
 * not replaced. */
static void
test_extended_mem_fixed_taken(nvrm_client *cl, nvrm_mem_params *p,
    nvrm_cpu_map_params *mp)
{
	nvrm_mem *m, *m3;
	void *area, *a, *a2;

	area = mmap(NULL, 64 * 1024, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(area != MAP_FAILED);
	munmap(area, 64 * 1024);
	mp->fixed = (uint64_t)(uintptr_t)area;
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu_at(m, mp, &a), NVRM_OK);
	memset(a, 0x5a, 16);
	/* another object asks for the same address */
	CHECK_EQ(nvrm_mem_alloc(cl, p, &m3), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu_at(m3, mp, &a2), NVRM_E_BUSY);
	/* an address above the user address space: refused by the kernel for
	 * another reason than an occupied range, so not BUSY */
	{
		uint64_t taken = mp->fixed;

		mp->fixed = 1ULL << 62;
		CHECK_EQ(nvrm_mem_map_cpu_at(m3, mp, &a2), NVRM_E_IO);
		CHECK(strstr(nvrm_client_errmsg(cl), "mmap of the device failed")
		    != NULL);
		mp->fixed = taken;
	}
	/* the mapping that is there keeps its bytes */
	CHECK_EQ(((unsigned char *)a)[0], 0x5a);
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, mp->fixed), NVRM_OK);
	nvrm_mem_free(m3);
	nvrm_mem_free(m);
}
