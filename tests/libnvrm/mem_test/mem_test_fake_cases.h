/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_fake_cases.h - 4 test cases: fake_device, va_gaps, gaps, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

static void
test_fake_device(void)
{
	nvrm_client *c1, *c2;
	struct rlimit old, lim;
	nvrm_open_opts o = { 0, 0, 0, 1 };
	char err[200];
	int fd, probe, n;

	setup("discrete,discrete", NULL);
	/* two clients on one GPU share the aperture; a client on another GPU does not */
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &c1, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &c2, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(bstats().clients, 2);
	nvrm_client_close(c1);
	nvrm_client_close(c2);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &c1, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 1), NULL, &c2, err, sizeof(err)), NVRM_OK);
	nvrm_client_close(c1);
	nvrm_client_close(c2);
	/* the aperture cannot be made when the process has no descriptor to spare */
	probe = open("/dev/null", O_RDONLY);
	getrlimit(RLIMIT_NOFILE, &old);
	lim = old;
	lim.rlim_cur = probe;
	CHECK_EQ(setrlimit(RLIMIT_NOFILE, &lim), 0);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &c1, err, sizeof(err)), NVRM_E_IO);
	CHECK(strstr(err, "cannot make the aperture") != NULL);
	setrlimit(RLIMIT_NOFILE, &old);
	close(probe);
	/* ... or sized */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_APERTURE_SIZE, 1);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &c1, err, sizeof(err)), NVRM_E_IO);
	CHECK(strstr(err, "cannot size the aperture") != NULL);
	expect_clean("aperture size");
	/* an export descriptor that cannot be sized, with the aperture in place */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_DESC_SIZE, 1);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &c1, err, sizeof(err)), NVRM_E_IO);
	CHECK(strstr(err, "cannot size a spare") != NULL);
	expect_clean("descriptor size");
	nvrm_fake_mem_fail_clear();
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &c1, err, sizeof(err)), NVRM_OK);
	nvrm_client_close(c1);
	/* an export descriptor made when descriptors run out */
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &c1, err, sizeof(err)), NVRM_OK);
	probe = open("/dev/null", O_RDONLY);
	getrlimit(RLIMIT_NOFILE, &old);
	lim = old;
	lim.rlim_cur = probe;
	CHECK_EQ(setrlimit(RLIMIT_NOFILE, &lim), 0);
	{
		nvrm_mem *m = NULL;
		nvrm_mem_params p = { 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };

		CHECK_EQ(nvrm_mem_alloc(c1, &p, &m), NVRM_OK);
		int held[NVRM_EXPORT_SLOTS_DEFAULT];

		for (n = 0; n < NVRM_EXPORT_SLOTS_DEFAULT; n++)
			CHECK_EQ(nvrm_mem_export_fd(m, &held[n]), NVRM_OK);
		/* the pool is empty: the on-demand open has no descriptor to use */
		CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_IO);
		CHECK(strstr(nvrm_client_errmsg(c1), "spare descriptor") != NULL);
		for (n = 0; n < NVRM_EXPORT_SLOTS_DEFAULT; n++)
			close(held[n]);
		nvrm_mem_free(m);
	}
	setrlimit(RLIMIT_NOFILE, &old);
	close(probe);
	nvrm_client_close(c1);
	teardown();
	expect_clean("fake device");
}


/* ---- cases that close the remaining branches ------------------------------- */

static void
test_va_gaps(void)
{
	nvrm_va *va = nvrm_va_new(0x1000, 0x5000);
	uint64_t a;

	/* a fully used space has no extent: a free then finds the end of the list */
	CHECK_EQ(nvrm_va_alloc(va, 0x4000, 0x1000, 1, 0x1000, &a), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 0);
	CHECK_EQ(nvrm_va_free(va, 0x2000, 0x1000), NVRM_OK);
	/* it extends the last extent when nothing follows it */
	CHECK_EQ(nvrm_va_free(va, 0x3000, 0x1000), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 1);
	/* it starts a new one after the last, not touching */
	CHECK_EQ(nvrm_va_free(va, 0x4800, 0x100), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 2);
	nvrm_va_destroy(va);
}

static void
test_export_pool_and_import_records(void)
{
	nvrm_client *cl;
	nvrm_mem *m, *m2;
	uint8_t buf[64];
	int fd, zfd;

	/* the export pool, in capability mode, with none left */
	cl = open_client(0, 0, 1);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	close(fd);
	capmode = 1;
	nvrm_capmode_hook = hook_capmode;
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_NOSLOT);
	CHECK(strstr(nvrm_client_errmsg(cl), "raise nvrm_open_opts.export_slots") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "export") != NULL);
	nvrm_capmode_hook = NULL;
	capmode = 0;
	nvrm_mem_free(m);
	nvrm_client_close(cl);

	/* a descriptor that is not an export record: right size, wrong content */
	cl = open_client(0, 0, 0);
	zfd = shm_open(SHM_ANON, O_RDWR, 0600);
	CHECK_EQ(ftruncate(zfd, 4096), 0);
	memset(buf, 0, sizeof(buf));
	CHECK_EQ(write(zfd, buf, sizeof(buf)), (ssize_t)sizeof(buf));
	CHECK_EQ(nvrm_mem_import_fd(cl, zfd, &m), NVRM_E_RM);
	CHECK(strstr(nvrm_client_errmsg(cl), "not an export") != NULL);
	close(zfd);
	/* an import finds its object when it is not the first in the device's list */
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	{
		nvrm_mem *m3, *im;

		m3 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
		CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);	/* the oldest object */
		CHECK_EQ(nvrm_mem_import_fd(cl, fd, &im), NVRM_OK);
		nvrm_mem_free(im);
		close(fd);
		nvrm_mem_free(m3);
	}
	/* write and rights failures of the export, with the slot consumed and nothing held */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_WRITE, 1);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_IO);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_RIGHTS, 1);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_CAPSICUM);
	nvrm_mem_free(m);
	nvrm_mem_free(m2);
	nvrm_client_close(cl);
}

static void
test_gaps(void)
{
	nvrm_client *cl, *cl2;
	nvrm_mem *m, *m2;
	nvrm_mem_params mp;
	nvrm_va_params vp;
	nvrm_gpu_map_params gp;
	nvrm_device *d;
	nvrm_open_opts oo = { 0, 0x80, 0, 0 };
	nvrm_fake_mem_stats st;
	uint64_t va, va2, vb;
	uint8_t buf[64];
	char err[100];

	setup("discrete,unified", "amd64");
	d = nvrm_device_get(ctx, 0);
	/* an error buffer of no length is accepted */
	cl = NULL;
	CHECK_EQ(nvrm_client_open(d, &oo, &cl, err, 0), NVRM_E_INVAL);
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	/* parameter structures that carry their own size */
	vp = (nvrm_va_params){ sizeof(vp), 0, 1 * MiB, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &vp, &va), NVRM_OK);
	vp = (nvrm_va_params){ sizeof(vp), 0, 1 * MiB, 0, 0 };
	CHECK_EQ(nvrm_va_reserve(cl, &vp, &va2), NVRM_OK);
	mp = (nvrm_mem_params){ sizeof(mp), NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &m), NVRM_OK);
	gp = (nvrm_gpu_map_params){ sizeof(gp), 0, va, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_OK);
	/* an address below every reservation */
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(map_gpu(m2, va - 4096, 0, 0, 0), NVRM_E_RANGE);
	CHECK_EQ(map_gpu(m2, va2 + 1 * MiB, 0, 0, 0), NVRM_E_RANGE);
	/* a client closed with objects, mappings, reservations and a CPU map in it */
	CHECK_EQ(nvrm_mem_map_cpu(m2, NVRM_CPU_READ, (void *[]){ NULL }), NVRM_OK);
	nvrm_client_close(cl);
	expect_clean("close with live objects");

	test_export_pool_and_import_records();

	/* a hole of a sparse reservation next to a mapping of another one */
	cl = open_client(0, 0, 0);
	va = reserve(cl, 1 * MiB, NVRM_VA_SPARSE, 0);
	vb = reserve(cl, 1 * MiB, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(map_gpu(m, vb + 4096, 0, 0, 0), NVRM_OK);
	memset(buf, 0xee, sizeof(buf));
	CHECK_EQ(nvrm_fake_gpu_access(cl, va, buf, sizeof(buf), 0), 0);
	CHECK_EQ(buf[0], 0);
	nvrm_mem_free(m);
	nvrm_client_close(cl);

	/* the backend's counters with a GPU that has no video memory in it */
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 1), NULL, &cl2, err, sizeof(err)), NVRM_OK);
	st = bstats();
	CHECK_EQ(st.vram_extents, 0);
	nvrm_client_close(cl2);
	/* an unknown host name falls back to the compiled-in one */
	setenv("NVRM_FAKE_HOST", "riscv", 1);
	cl = open_client(0, 0, 0);
	nvrm_client_close(cl);
	/* the descriptor limit helper on a descriptor that cannot widen */
	{
		cap_rights_t r;
		int p2[2];

		CHECK_EQ(pipe(p2), 0);
		cap_rights_init(&r, CAP_READ);
		CHECK_EQ(cap_rights_limit(p2[0], &r), 0);
		CHECK_EQ(nvrm_cap_limit_desc(p2[0], NVRM_DESC_MAP), NVRM_E_CAPSICUM);
		CHECK_EQ(nvrm_cap_limit_desc(p2[0], NVRM_DESC_EXPORT), NVRM_OK);
		close(p2[0]);
		close(p2[1]);
	}
	teardown();
	expect_clean("gaps");
}

/* ---- the main program -------------------------------------------------------- */

/* ---- releases the RM refuses ---------------------------------------------- */

static uint64_t
failed_releases(nvrm_client *cl)
{
	nvrm_client_stats st = { 0 };

	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	return (st.failed_releases);
}

static void
test_cpu_unmap_and_alloc_cleanup_failures(nvrm_client *cl)
{
	nvrm_client_stats st = { 0 };
	nvrm_mem_info mi = { 0 };
	nvrm_mem *m3;
	void *cpu;

	/* a CPU unmap the RM refuses: the CPU side is gone either way */
	m3 = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0);
	CHECK_EQ(nvrm_mem_map_cpu(m3, NVRM_CPU_READ | NVRM_CPU_WRITE, &cpu), NVRM_OK);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_UNMAP_CPU, 1);
	CHECK_EQ(nvrm_mem_unmap_cpu(m3), NVRM_E_RM);
	CHECK_EQ(failed_releases(cl), 6);
	/* the contract: a refused unmap still removed the mapping from the
	 * caller's address space (no page of the range is mapped) */
	{
		char vec[16];

		CHECK(mincore(cpu, 4096, vec) != 0 && errno == ENOMEM);
	}
	CHECK_EQ(nvrm_mem_info_get(m3, &mi), NVRM_OK);
	CHECK_EQ(mi.cpu_mapped, 0);
	stats_get(cl, &st);
	CHECK_EQ(st.live_cpu_maps, 0);
	/* ... and inside a free */
	CHECK_EQ(nvrm_mem_map_cpu(m3, NVRM_CPU_READ, &cpu), NVRM_OK);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_UNMAP_CPU, 1);
	nvrm_mem_free(m3);
	CHECK_EQ(failed_releases(cl), 7);
	/* an object the core cannot record, whose free is refused as well */
	{
		nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };
		nvrm_mem *x = NULL;
		int n;

		for (n = 1; n < 10; n++) {
			fail_calloc_at(n);
			nvrm_fake_mem_fail(NVRM_FAKE_OP_FREE, 1);
			if (nvrm_mem_alloc(cl, &mp, &x) == NVRM_OK) {
				fail_calloc_at(0);
				nvrm_fake_mem_fail(NVRM_FAKE_OP_FREE, 0);
				nvrm_mem_free(x);
				break;
			}
			fail_calloc_at(0);
			CHECK(strstr(nvrm_client_errmsg(cl), "out of") != NULL);
		}
		CHECK(n > 2 && n < 10);
		CHECK(failed_releases(cl) >= 8);
	}
}

static void
test_release_failures(void)
{
	nvrm_client *cl;
	nvrm_client_stats st = { 0 };
	nvrm_va_params p;
	nvrm_mem *m, *m2;
	uint64_t va, va2, got;

	setup("discrete", NULL);
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 2, 0);
	va = reserve(cl, 1 * MiB, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 64 * KiB);
	CHECK_EQ(map_gpu(m, va, 0, 0, 0), NVRM_OK);
	/* an unmap the RM refuses: the mapping stays, and a retry works */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_UNMAP_GPU, 1);
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va), NVRM_E_RM);
	CHECK(strstr(nvrm_client_errmsg(cl), "injected") != NULL);
	CHECK_EQ(failed_releases(cl), 1);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 1);
	CHECK_EQ(map_gpu(m, va, 0, 0, 0), NVRM_E_RANGE);
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 0);
	/* a reservation release the RM refuses: it stays, its addresses are
	 * not handed out again, and a retry works */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_VA_RELEASE, 1);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_E_RM);
	CHECK_EQ(failed_releases(cl), 2);
	stats_get(cl, &st);
	CHECK_EQ(st.live_reservations, 1);
	nvrm_fake_inject_va_granule(4096);	/* the address is the test's, not a multiple of the granule */
	p = (nvrm_va_params){ 0, 0, 64 * KiB, 0, va };
	CHECK_EQ(nvrm_va_reserve(cl, &p, &got), NVRM_E_RANGE);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &got), NVRM_OK);
	CHECK_EQ(nvrm_va_release(cl, got), NVRM_OK);
	nvrm_fake_inject_va_granule(0);
	/* an unmap refused while the object is freed: the mapping is kept as
	 * an orphan, so its addresses stay out of use and the reservation busy */
	va2 = reserve(cl, 1 * MiB, 0, 0);
	CHECK_EQ(map_gpu(m, va2, 0, 0, 0), NVRM_OK);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_UNMAP_GPU, 1);
	nvrm_mem_free(m);
	CHECK_EQ(failed_releases(cl), 3);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 0);
	CHECK_EQ(st.live_mem, 0);
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 64 * KiB);
	CHECK_EQ(map_gpu(m2, va2, 0, 0, 0), NVRM_E_RANGE);
	CHECK_EQ(map_gpu(m2, va2 + 64 * KiB, 0, 0, 0), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_gpu(m2, va2 + 64 * KiB), NVRM_OK);
	CHECK_EQ(nvrm_va_release(cl, va2), NVRM_E_BUSY);
	CHECK(strstr(nvrm_client_errmsg(cl), "failed_releases") != NULL);
	/* a free the RM refuses: counted, the object stays with the client */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_FREE, 1);
	nvrm_mem_free(m2);
	CHECK(strstr(nvrm_client_errmsg(cl), "injected") != NULL);
	CHECK_EQ(failed_releases(cl), 4);
	CHECK(bstats().objects >= 2);
	/* ... registered user pages too */
	{
		static char pages[2 * 65536] __attribute__((aligned(65536)));
		nvrm_mem *u = NULL;

		CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &u), NVRM_OK);
		nvrm_fake_mem_fail(NVRM_FAKE_OP_FREE, 1);
		nvrm_mem_free(u);
		CHECK_EQ(failed_releases(cl), 5);
	}
	test_cpu_unmap_and_alloc_cleanup_failures(cl);
	/* the close releases what is left, a refusal among it: the fake, like
	 * the RM, frees the client with everything still in it */
	(void)reserve(cl, 64 * KiB, 0, 0);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_VA_RELEASE, 1);
	nvrm_client_close(cl);
	expect_clean("release failures");
	teardown();
}
