/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_device_cases.h - 4 test cases: device_attr, readback, loop, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

static int
hook_check(int a, const volatile void *p, unsigned w, int wr)
{
	(void)a; (void)p; (void)w; (void)wr;
	return (refuse ? -1 : 0);
}

/* The rule on an arm64 host with the Altra fallback: Device memory.  Every
 * access the library makes is aligned and at most 8 bytes wide, for every
 * start and every length, and the fake checks each one the way the hardware
 * would. */
static void
test_device_attr(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_fake_mem_stats before, after;
	uint8_t src[40], dst[40];
	void *addr;
	unsigned off, len;
	int bad = 0;

	/* on arm64: the unified GPU's VRAM is system memory, so cached, whatever
	 * os_device_wc_active says; the discrete GPU's VRAM is a BAR, and its
	 * profile does not report the flag, so Device */
	setup("unified", "arm64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 4096, 0);
	nvrm_mem_info_get(m, &mi);
	/* the unified GPU has no video memory: its VRAM is system memory, cached */
	CHECK_EQ(mi.cpu_attr, NVRM_ATTR_CACHED);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();

	setup("discrete", "arm64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 4096, 0);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.place, NVRM_PLACE_VIDMEM);
	CHECK_EQ(mi.cpu_attr, NVRM_ATTR_DEVICE);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &addr), NVRM_OK);
	before = bstats();
	for (off = 0; off < 17; off++)
		for (len = 0; len < 33; len++) {
			fill(src, len, off * 7 + len);
			memset(dst, 0, sizeof(dst));
			if (nvrm_mem_write(m, 100 + off, src, len) != NVRM_OK ||
			    nvrm_mem_read(m, 100 + off, dst, len) != NVRM_OK ||
			    memcmp(src, dst, len) != 0)
				bad++;
		}
	after = bstats();
	CHECK_EQ(bad, 0);
	CHECK_EQ(after.traps, before.traps);
	CHECK(after.checked > before.checked + 1000);
	/* the check itself can fail: an unaligned or odd-width primitive access is trapped,
	 * a cached or write-combined one is never checked against the rule */
	CHECK_EQ(nvrm_fake_mem_ops.cpu_access(NVRM_ATTR_DEVICE, (void *)((uintptr_t)addr + 2), 4, 0), -1);
	CHECK_EQ(nvrm_fake_mem_ops.cpu_access(NVRM_ATTR_DEVICE, (void *)((uintptr_t)addr + 1), 2, 1), -1);
	CHECK_EQ(nvrm_fake_mem_ops.cpu_access(NVRM_ATTR_DEVICE, addr, 3, 0), -1);
	CHECK_EQ(nvrm_fake_mem_ops.cpu_access(NVRM_ATTR_DEVICE, addr, 16, 0), -1);
	CHECK_EQ(nvrm_fake_mem_ops.cpu_access(NVRM_ATTR_DEVICE, addr, 0, 0), -1);
	CHECK_EQ(nvrm_fake_mem_ops.cpu_access(NVRM_ATTR_DEVICE, addr, 8, 0), 0);
	CHECK_EQ(nvrm_fake_mem_ops.cpu_access(NVRM_ATTR_WC, (void *)((uintptr_t)addr + 1), 8, 0), 0);
	CHECK_EQ(bstats().traps, after.traps + 5);
	/* an access the trap refuses is an error of the call, with the reason */
	{
		static nvrm_mem_ops patched;

		patched = *cl->mops;
		patched.cpu_access = hook_check;
		cl->mops = &patched;
		refuse = 1;
		CHECK_EQ(nvrm_mem_write(m, 0, src, 8), NVRM_E_INVAL);
		CHECK(strstr(nvrm_client_errmsg(cl), "trapped") != NULL);
		refuse = 0;
		patched.cpu_access = NULL;
		CHECK_EQ(nvrm_mem_write(m, 0, src, 8), NVRM_OK);	/* a backend with no check */
		cl->mops = &nvrm_fake_mem_ops;
	}
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();

	/* amd64 host, and arm64 where write-combining is Normal memory: unaligned is fine */
	setup("discrete", "amd64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 4096, 0);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_attr, NVRM_ATTR_WC);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
	/* the compiled-in default of the host when nothing says otherwise */
	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 4096, 0);
	nvrm_mem_info_get(m, &mi);
#ifdef __aarch64__
	CHECK_EQ(mi.cpu_attr, NVRM_ATTR_DEVICE);
#else
	CHECK_EQ(mi.cpu_attr, NVRM_ATTR_WC);
#endif
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
}

/* ---- read-back ------------------------------------------------------------ */

/* The acceptance read-back: 1 MiB of a pseudo-random pattern into video
 * memory and into system memory by the CPU, read back by the CPU and by the
 * GPU model through its VA mapping, and the other way round. */
static void
test_readback(void)
{
	static const struct { int kind; const char *profile; } cases[] = {
		{ NVRM_MEM_VRAM, "discrete" },
		{ NVRM_MEM_SYSMEM, "discrete" },
		{ NVRM_MEM_VRAM, "unified" },
	};
	static const char *hosts[] = { "amd64", "arm64" };
	nvrm_client *cl;
	nvrm_mem *m;
	uint8_t *want = malloc(1 * MiB), *got = malloc(1 * MiB);
	uint64_t va, traps0 = bstats().traps;
	unsigned c, h;

	for (h = 0; h < 2; h++)
		for (c = 0; c < 3; c++) {
			setup(cases[c].profile, hosts[h]);
			cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
			m = alloc_mem(cl, cases[c].kind, 1 * MiB, 64 * KiB);
			va = reserve(cl, 4 * MiB, 0, 0);
			CHECK_EQ(map_gpu(m, va + 1 * MiB, 0, 0, 0), NVRM_OK);
			CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE,
			    (void *[]){ NULL }), NVRM_OK);
			/* CPU writes, CPU and GPU read */
			fill(want, 1 * MiB, 21 + c);
			CHECK_EQ(nvrm_mem_write(m, 0, want, 1 * MiB), NVRM_OK);
			memset(got, 0, 1 * MiB);
			CHECK_EQ(nvrm_mem_read(m, 0, got, 1 * MiB), NVRM_OK);
			CHECK(memcmp(want, got, 1 * MiB) == 0);
			memset(got, 0, 1 * MiB);
			CHECK_EQ(nvrm_fake_gpu_access(cl, va + 1 * MiB, got, 1 * MiB, 0), 0);
			CHECK(memcmp(want, got, 1 * MiB) == 0);
			/* GPU writes, CPU reads */
			fill(want, 1 * MiB, 90 + c);
			CHECK_EQ(nvrm_fake_gpu_access(cl, va + 1 * MiB, want, 1 * MiB, 1), 0);
			memset(got, 0, 1 * MiB);
			CHECK_EQ(nvrm_mem_read(m, 0, got, 1 * MiB), NVRM_OK);
			CHECK(memcmp(want, got, 1 * MiB) == 0);
			nvrm_mem_free(m);
			nvrm_client_close(cl);
			teardown();
		}
	CHECK_EQ(bstats().traps, traps0);
	free(want);
	free(got);
	expect_clean("readback");
}

/* ---- the 100k loop ---------------------------------------------------------- */

static void
test_loop(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_client_stats st = { sizeof(st) };
	nvrm_fake_mem_stats b0, b1;
	nvrm_gpu_map_params gp;
	uint64_t va;
	unsigned i;
	int bad = 0;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	va = reserve(cl, 4 * MiB, 0, 0);
	b0 = bstats();
	for (i = 0; i < 100000; i++) {
		nvrm_mem_params p = { 0, i % 2 ? NVRM_MEM_VRAM : NVRM_MEM_SYSMEM,
		    0, 0, 4096 * (1 + i % 16), 0, 0 };

		if (nvrm_mem_alloc(cl, &p, &m) != NVRM_OK) {
			bad++;
			break;
		}
		if (i % 4 == 0) {
			gp = (nvrm_gpu_map_params){ 0, 0, va, 0, 0 };
			bad += nvrm_mem_map_gpu(m, &gp) != NVRM_OK;
		}
		nvrm_mem_free(m);
	}
	CHECK_EQ(bad, 0);
	stats_get(cl, &st);
	CHECK_EQ(st.allocs, 100000);
	CHECK_EQ(st.frees, 100000);
	CHECK(st.live_mem == 0 && st.live_bytes == 0 && st.live_gpu_maps == 0);
	b1 = bstats();
	CHECK_EQ(b1.objects, b0.objects);
	CHECK_EQ(b1.gpu_maps, 0);
	CHECK_EQ(b1.vram_free, b0.vram_free);
	CHECK_EQ(b1.sys_free, b0.sys_free);
	CHECK_EQ(b1.vram_extents, 1);
	CHECK_EQ(b1.sys_extents, 1);
	nvrm_client_close(cl);
	teardown();
	expect_clean("loop");
}

/* ---- sharing ------------------------------------------------------------- */

static void
test_share_readback_and_lifetime(void)
{
	nvrm_client *a, *b;
	nvrm_mem *m, *im;
	nvrm_mem_info mi = { sizeof(mi) };
	uint8_t buf[4096], back[4096];
	cap_rights_t rights;
	nvrm_open_opts o = { 0, NVRM_OPEN_ALLOW_MAP, 0, 0 };
	char err[100];
	void *addr;
	int fd, p[2];

	setup("discrete", "amd64");
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &a, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &b, err, sizeof(err)), NVRM_OK);
	m = alloc_mem(a, NVRM_MEM_VRAM, 64 * KiB, 64 * KiB);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &addr), NVRM_OK);
	fill(buf, sizeof(buf), 5);
	CHECK_EQ(nvrm_mem_write(m, 4096, buf, sizeof(buf)), NVRM_OK);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	/* the descriptor can only be read */
	CHECK_EQ(cap_rights_get(fd, &rights), 0);
	CHECK(cap_rights_is_set(&rights, CAP_READ));
	CHECK(!cap_rights_is_set(&rights, CAP_WRITE));
	CHECK(!cap_rights_is_set(&rights, CAP_IOCTL));
	CHECK(!cap_rights_is_set(&rights, CAP_MMAP_RW));
	/* the other client imports it and sees the same memory */
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_OK);
	CHECK_EQ(nvrm_mem_info_get(im, &mi), NVRM_OK);
	CHECK_EQ(mi.kind, NVRM_MEM_IMPORTED);
	CHECK_EQ(mi.place, NVRM_PLACE_VIDMEM);
	CHECK_EQ(mi.bytes, 64 * KiB);
	CHECK_EQ(mi.page_size, 64 * KiB);
	CHECK_EQ(nvrm_mem_map_cpu(im, NVRM_CPU_READ, &addr), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(im, 4096, back, sizeof(back)), NVRM_OK);
	CHECK(memcmp(buf, back, sizeof(buf)) == 0);
	/* importing again gives another object on the same memory */
	{
		nvrm_mem *im2;

		CHECK_EQ(nvrm_mem_import_fd(b, fd, &im2), NVRM_OK);
		nvrm_mem_free(im2);
	}
	/* the exporter may free its object: the memory lives while an import does */
	nvrm_mem_free(m);
	CHECK_EQ(nvrm_mem_read(im, 4096, back, sizeof(back)), NVRM_OK);
	CHECK(memcmp(buf, back, sizeof(buf)) == 0);
	nvrm_mem_free(im);
	close(fd);
	/* not an export descriptor */
	CHECK_EQ(pipe(p), 0);
	CHECK_EQ(nvrm_mem_import_fd(b, p[0], &im), NVRM_E_RM);
	CHECK(strstr(nvrm_client_errmsg(b), "not an export") != NULL);
	{
		/* a record that names no object (the exporter's client is closed) */
		nvrm_mem *m2;
		int fd2;

		m2 = alloc_mem(a, NVRM_MEM_SYSMEM, 4096, 0);
		CHECK_EQ(nvrm_mem_export_fd(m2, &fd2), NVRM_OK);
		nvrm_mem_free(m2);
		nvrm_client_close(a);	/* drops the export's hold */
		a = NULL;
		CHECK_EQ(nvrm_mem_import_fd(b, fd2, &im), NVRM_E_RM);
		CHECK(strstr(nvrm_client_errmsg(b), "gone") != NULL);
		close(fd2);
	}
	close(p[0]);
	close(p[1]);
	nvrm_client_close(b);
	teardown();
	expect_clean("share");
}

static void
test_share_import_and_export_refusals(void)
{
	nvrm_client *b;
	nvrm_mem *m, *im;
	char err[100];
	int fd, n;

	/* a record for another GPU is refused */
	setup("discrete,unified", "amd64");
	{
		nvrm_client *c1, *c2;
		nvrm_mem *m1;
		int f;

		CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), NULL, &c1, err, sizeof(err)), NVRM_OK);
		CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 1), NULL, &c2, err, sizeof(err)), NVRM_OK);
		m1 = alloc_mem(c1, NVRM_MEM_SYSMEM, 4096, 0);
		CHECK_EQ(nvrm_mem_export_fd(m1, &f), NVRM_OK);
		CHECK_EQ(nvrm_mem_import_fd(c2, f, &im), NVRM_E_RM);
		CHECK(strstr(nvrm_client_errmsg(c2), "not on this GPU") != NULL);
		close(f);
		nvrm_mem_free(m1);
		nvrm_client_close(c1);
		nvrm_client_close(c2);
	}
	teardown();

	/* failures: the backend's, the descriptors', allocation */
	setup("discrete", "amd64");
	b = open_client(0, 0, 2);
	m = alloc_mem(b, NVRM_MEM_SYSMEM, 4096, 0);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_EXPORT, 1);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_RM);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_IMPORT, 1);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_RM);
	for (n = 1; n < 10; n++) {
		fail_calloc_at(n);
		if (nvrm_mem_import_fd(b, fd, &im) == NVRM_OK) {
			fail_calloc_at(0);
			nvrm_mem_free(im);
			break;
		}
		fail_calloc_at(0);
	}
	CHECK(n > 1 && n < 10);
	close(fd);
	/* the export's own bookkeeping cannot allocate */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_NOMEM);
	fail_calloc_at(0);
	/* two exports, so the list grows past one entry */
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	close(fd);
	/* the descriptors: export slots are single use (2 here) */
	{
		nvrm_client_stats st = { sizeof(st) };

		stats_get(b, &st);
		CHECK_EQ(st.spare_descriptors, 0);
	}
	nvrm_mem_free(m);
	nvrm_client_close(b);
	teardown();
	expect_clean("share failures");
}

static void
test_share(void)
{

	test_share_readback_and_lifetime();
	test_share_import_and_export_refusals();
}
