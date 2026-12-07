/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_default_cases.h - 6 test cases: default_page, import_unexported, spare_rights, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

static void
test_default_page(void)
{
	nvrm_client *cl;
	nvrm_mem_info mi = { 0 };
	nvrm_mem *m;
	nvrm_fake_mem_stats b0, b1;
	nvrm_mem *a, *b;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	/* video memory of at least 64 KiB: 64 KiB pages; smaller: 4 KiB */
	m = alloc_mem(cl, NVRM_MEM_VRAM, 100 * KiB, 0);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.page_size, 64 * KiB);
	CHECK_EQ(mi.bytes, 128 * KiB);
	nvrm_mem_free(m);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 60 * KiB, 0);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.page_size, 4 * KiB);
	nvrm_mem_free(m);
	/* the default video memory page needs a reservation aligned to it: a
	 * 4 KiB aligned one may start off a 64 KiB boundary, a 64 KiB aligned
	 * one (the nvrm_mem(3) example) never does */
	{
		nvrm_va_params small = { 0, 0, 4 * KiB, 0, 0 };
		nvrm_va_params vp4 = { 0, 0, 1 * MiB, 0, 0 };
		nvrm_va_params vp64 = { 0, 0, 1 * MiB, 64 * KiB, 0 };
		uint64_t a0, a4, a64;

		CHECK_EQ(nvrm_va_reserve(cl, &small, &a0), NVRM_OK);
		CHECK_EQ(nvrm_va_reserve(cl, &vp4, &a4), NVRM_OK);
		CHECK_EQ(nvrm_va_reserve(cl, &vp64, &a64), NVRM_OK);
		m = alloc_mem(cl, NVRM_MEM_VRAM, 1 * MiB, 0);
		CHECK((a4 & (64 * KiB - 1)) != 0);
		CHECK_EQ(map_gpu(m, a4, 0, 0, 0), NVRM_E_INVAL);
		CHECK_EQ(map_gpu(m, a64, 0, 0, 0), NVRM_OK);
		nvrm_mem_free(m);
		nvrm_va_release(cl, a0);
		nvrm_va_release(cl, a4);
		nvrm_va_release(cl, a64);
	}
	/* system memory: 4 KiB, whatever the size */
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 1 * MiB, 0);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.page_size, 4 * KiB);
	nvrm_mem_free(m);
	/* a host with 16 KiB pages: objects are placed host page aligned, so
	 * that a CPU mapping of each is an mmap at an aligned offset */
	b0 = bstats();
	nvrm_fake_mem_host_page(16 * KiB);
	a = alloc_mem(cl, NVRM_MEM_SYSMEM, 4 * KiB, 4 * KiB);
	b = alloc_mem(cl, NVRM_MEM_SYSMEM, 4 * KiB, 4 * KiB);
	b1 = bstats();
	CHECK_EQ(b1.sys_extents, b0.sys_extents + 1);	/* a 12 KiB hole */
	nvrm_mem_free(a);
	nvrm_mem_free(b);
	nvrm_fake_mem_host_page(0);
	a = alloc_mem(cl, NVRM_MEM_SYSMEM, 4 * KiB, 4 * KiB);
	b = alloc_mem(cl, NVRM_MEM_SYSMEM, 4 * KiB, 4 * KiB);
	b1 = bstats();
	CHECK_EQ(b1.sys_extents, b0.sys_extents);
	nvrm_mem_free(a);
	nvrm_mem_free(b);
	nvrm_client_close(cl);
	expect_clean("default page");
	teardown();
	/* a GPU with no video memory of its own: VRAM is system memory, 4 KiB */
	setup("unified", NULL);
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 1 * MiB, 0);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.place, NVRM_PLACE_SYSMEM);
	CHECK_EQ(mi.page_size, 4 * KiB);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
	/* a GPU whose page sizes are not known: 4 KiB, the one size always valid */
	setup("unknown", NULL);
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 128 * KiB, 0);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.place, NVRM_PLACE_VIDMEM);
	CHECK_EQ(mi.page_size, 4 * KiB);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
}

/* ---- an import names only an exported object ------------------------------ */

static void
test_import_unexported(void)
{
	struct { uint64_t magic, dev, serial; } rec;
	nvrm_client *cl;
	nvrm_mem *m1, *m2, *im = NULL;
	int fd, forged;

	setup("discrete", NULL);
	cl = open_client(0, 0, 2);
	m1 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);	/* the next serial */
	CHECK_EQ(nvrm_mem_export_fd(m1, &fd), NVRM_OK);
	CHECK_EQ(pread(fd, &rec, sizeof(rec), 0), (ssize_t)sizeof(rec));
	close(fd);
	/* the record of m1, pointed at m2, which was never exported */
	rec.serial++;
	forged = shm_open(SHM_ANON, O_RDWR, 0600);
	CHECK_EQ(ftruncate(forged, 64), 0);
	CHECK_EQ(pwrite(forged, &rec, sizeof(rec), 0), (ssize_t)sizeof(rec));
	CHECK_EQ(nvrm_mem_import_fd(cl, forged, &im), NVRM_E_RM);
	CHECK(strstr(nvrm_client_errmsg(cl), "never exported") != NULL);
	/* the true record still imports */
	rec.serial--;
	CHECK_EQ(pwrite(forged, &rec, sizeof(rec), 0), (ssize_t)sizeof(rec));
	CHECK_EQ(nvrm_mem_import_fd(cl, forged, &im), NVRM_OK);
	close(forged);
	nvrm_mem_free(im);
	nvrm_mem_free(m1);
	nvrm_mem_free(m2);
	nvrm_client_close(cl);
	expect_clean("import unexported");
	teardown();
}

/* ---- the spares a client holds, and the fault switches -------------------- */

static void
test_spare_rights(void)
{
	nvrm_client *cl;
	nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };
	nvrm_mem *m;
	cap_rights_t r;
	unsigned i;
	int fd;

	setup("discrete", NULL);
	/* no ALLOW_MAP: no mapping spare, and the export spares carry no
	 * mapping right and cannot be mapped */
	cl = open_client(0, 0, 0);
	CHECK_EQ(cl->pool[NVRM_DESC_MAP].n, 0);
	CHECK_EQ(cl->pool[NVRM_DESC_EXPORT].n, NVRM_EXPORT_SLOTS_DEFAULT);
	for (i = 0; i < cl->pool[NVRM_DESC_EXPORT].n; i++) {
		fd = cl->pool[NVRM_DESC_EXPORT].fd[i];
		CHECK_EQ(cap_rights_get(fd, &r), 0);
		CHECK(!cap_rights_is_set(&r, CAP_MMAP_R));
		CHECK(!cap_rights_is_set(&r, CAP_MMAP_W));
		CHECK(!cap_rights_is_set(&r, CAP_IOCTL));
		CHECK(mmap(NULL, 64, PROT_READ, MAP_SHARED, fd, 0) == MAP_FAILED);
	}
	/* an export narrows its spare to read only */
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	CHECK_EQ(cap_rights_get(fd, &r), 0);
	CHECK(!cap_rights_is_set(&r, CAP_PWRITE));
	CHECK(cap_rights_is_set(&r, CAP_PREAD));
	close(fd);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	/* an armed fault that was never reached is disarmed by the clear, and
	 * an operation out of range is ignored */
	cl = open_client(0, 0, 0);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_ALLOC, 1);
	nvrm_fake_mem_fail(0, 1);
	nvrm_fake_mem_fail(NVRM_FAKE_OP__COUNT, 1);
	nvrm_fake_mem_fail(-1, 1);
	nvrm_fake_mem_fail_clear();
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &m), NVRM_OK);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	expect_clean("spare rights");
	teardown();
}

/* A client closed with an object still allocated: the close frees it, and
 * the sweep finds nothing left (no object, no leak). */
static void
test_close_frees_mem(void)
{
	nvrm_client *cl;
	nvrm_mem *m;

	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK(m != NULL);
	nvrm_client_close(cl);
	teardown();
	expect_clean("close sweep");
}

/* ---- fork children ------------------------------------------------------- */

static pid_t
other_pid(void)
{
	return (getpid() + 1);
}

static pid_t
this_pid(void)
{
	return (getpid());
}

static void
test_fork_child(void)
{
	nvrm_client *cl;
	nvrm_mem *m, *unmapped, *x = NULL;
	nvrm_va_params vp = { 0, 0, 1 * MiB, 0, 0 };
	nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };
	nvrm_gpu_map_params gp;
	nvrm_client_stats st = { 0 };
	nvrm_fake_mem_stats before;
	static char pages[65536] __attribute__((aligned(65536)));
	uint64_t va, va2, spare;
	unsigned char back[4];
	int fd, fd2;
	void *p;

	setup("discrete", "amd64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	va = reserve(cl, 2 * MiB, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0);
	CHECK_EQ(map_gpu(m, va, 0, 0, 0), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	/* An unmapped object keeps the child free check independent of the
	 * fake backend's rule that a live GPU mapping holds its object. */
	unmapped = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	spare = st.spare_descriptors;
	before = bstats();
	nvrm_getpid_hook = other_pid;
#define CHILD_DENIED(call) do { \
	CHECK_EQ((call), NVRM_E_DENIED); \
	CHECK(strstr(nvrm_client_errmsg(cl), "fork() child") != NULL); \
	CHECK(strstr(nvrm_client_errmsg(cl), "release") != NULL); \
} while (0)
	CHILD_DENIED(nvrm_va_reserve(cl, &vp, &va2));
	CHILD_DENIED(nvrm_mem_alloc(cl, &mp, &x));
	CHILD_DENIED(nvrm_mem_register_user(cl, pages, 65536, &x));
	gp = (nvrm_gpu_map_params){ 0, 0, va + 1 * MiB, 0, 0 };
	CHILD_DENIED(nvrm_mem_map_gpu(m, &gp));
	CHILD_DENIED(nvrm_mem_export_fd(m, &fd2));
	CHILD_DENIED(nvrm_mem_import_fd(cl, fd, &x));
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.spare_descriptors, spare);
	/* the overmap would tell the driver to forget the parent's mapping */
	CHILD_DENIED(nvrm_mem_overmap_cpu(m, (uint64_t)(uintptr_t)p, 0));
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHILD_DENIED(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p));
	{
		nvrm_cpu_map_params mp = { sizeof(mp) };

		mp.prot = NVRM_CPU_READ;
		CHILD_DENIED(nvrm_mem_map_cpu_at(m, &mp, &p));
	}
#undef CHILD_DENIED
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va), NVRM_OK);
	nvrm_mem_free(unmapped);
	nvrm_mem_free(m);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_mem, 0);
	CHECK_EQ(st.live_reservations, 0);
	CHECK_EQ(st.live_gpu_maps, 0);
	CHECK_EQ(st.live_cpu_maps, 0);
	CHECK_EQ(st.failed_releases, 0);
	/* Child releases free only their own backend records: the parent's fake
	 * GPU objects, including the still-valid GPU mapping, are untouched. */
	CHECK_EQ(bstats().clients, before.clients);
	CHECK_EQ(bstats().objects, before.objects);
	CHECK_EQ(bstats().reservations, before.reservations);
	CHECK_EQ(bstats().gpu_maps, before.gpu_maps);
	CHECK_EQ(nvrm_fake_gpu_access(cl, va, back, sizeof(back), 0), 0);
	close(fd);
	nvrm_getpid_hook = NULL;
	/* A new wrapper is not taken as mapped, whatever address the allocator
	 * gives it: its free reaches the backend at once and the object goes. */
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0);
	x = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0);
	CHECK(x != NULL);
	nvrm_mem_free(x);
	CHECK_EQ(bstats().objects, before.objects + 1);
	nvrm_mem_free(m);
	CHECK_EQ(bstats().objects, before.objects);
	CHECK_EQ(failed_releases(cl), 0);
	nvrm_client_close(cl);
	teardown();
	expect_clean("fork child");
}

/* Registered user pages carry no fake object: GPU maps of two of them are
 * told apart by their pages, and a fork child frees such a wrapper locally. */
static void
test_fork_user_pages(void)
{
	nvrm_client *cl;
	nvrm_mem *a, *b, *c, *d;
	static char pages[4 * 65536] __attribute__((aligned(65536)));
	nvrm_client_stats st = { 0 };
	uint64_t va;

	setup("discrete", "amd64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	va = reserve(cl, 2 * MiB, 0, 0);
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &a), NVRM_OK);
	CHECK_EQ(nvrm_mem_register_user(cl, pages + 65536, 65536, &b), NVRM_OK);
	CHECK_EQ(nvrm_mem_register_user(cl, pages + 2 * 65536, 65536, &c),
	    NVRM_OK);
	CHECK_EQ(nvrm_mem_register_user(cl, pages + 3 * 65536, 65536, &d),
	    NVRM_OK);
	CHECK_EQ(map_gpu(a, va, 0, 0, 0), NVRM_OK);
	CHECK_EQ(map_gpu(b, va + 65536, 0, 0, 0), NVRM_OK);
	/* The newest map (b) is searched first and must be skipped for a. */
	CHECK_EQ(nvrm_mem_unmap_gpu(a, va), NVRM_OK);
	/* An unmapped wrapper is not held by b's map: its free reaches the
	 * backend, where an injected failure is seen (a held one would not). */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_FREE, 1);
	nvrm_mem_free(c);
	CHECK_EQ(failed_releases(cl), 1);
	nvrm_getpid_hook = other_pid;
	nvrm_mem_free(d);			/* a child: its wrapper only */
	nvrm_getpid_hook = NULL;
	CHECK_EQ(nvrm_mem_unmap_gpu(b, va + 65536), NVRM_OK);
	nvrm_mem_free(b);
	nvrm_mem_free(a);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.failed_releases, 1);
	nvrm_client_close(cl);
	teardown();
	expect_clean("fork user pages");
}
