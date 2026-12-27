/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_map_cases.h - 4 test cases: map_gpu, gpu_model, sparse, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

static void
test_map_gpu(void)
{
	nvrm_client *cl;
	nvrm_mem *m, *m2;
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_client_stats st = { sizeof(st) };
	nvrm_gpu_map_params gp;
	uint64_t va;
	int n;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 256 * KiB, 64 * KiB);
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 64 * KiB);
	va = reserve(cl, 1 * MiB, 0, 0);
	/* a mapping inside the reservation, whole object */
	CHECK_EQ(map_gpu(m, va, 0, 0, 0), NVRM_OK);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.gpu_maps, 1);
	/* overlaps: whole, partial, the start, the last byte */
	CHECK_EQ(map_gpu(m2, va, 0, 0, 0), NVRM_E_RANGE);
	CHECK_EQ(map_gpu(m2, va + 128 * KiB, 0, 0, 0), NVRM_E_RANGE);
	CHECK_EQ(map_gpu(m2, va + 256 * KiB - 64 * KiB, 0, 0, 0), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "overlaps") != NULL);
	/* adjacent is fine */
	CHECK_EQ(map_gpu(m2, va + 256 * KiB, 0, 0, 0), NVRM_OK);
	/* outside every reservation, and straddling the end of one */
	CHECK_EQ(map_gpu(m2, va + 1 * MiB, 0, 0, 0), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "inside one reservation") != NULL);
	CHECK_EQ(map_gpu(m, va + 1 * MiB - 64 * KiB, 0, 0, 0), NVRM_E_RANGE);	/* starts inside, ends past */
	CHECK(strstr(nvrm_client_errmsg(cl), "inside one reservation") != NULL);
	CHECK_EQ(map_gpu(m2, UINT64_MAX - 0xfff, 0, 0, 0), NVRM_E_INVAL);	/* not aligned to the object's pages */
	CHECK_EQ(map_gpu(m2, 0xffffffffffff0000ULL, 0, 0, 0), NVRM_E_RANGE);	/* wraps */
	/* argument errors */
	gp = (nvrm_gpu_map_params){ 5, 0, va + 512 * KiB, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m2, &gp), NVRM_E_INVAL);
	CHECK_EQ(map_gpu(m2, va + 512 * KiB, 0, 0, 0x10), NVRM_E_INVAL);
	CHECK_EQ(map_gpu(m2, va + 512 * KiB, 64 * KiB, 0, 0), NVRM_E_RANGE);	/* offset past the end */
	CHECK_EQ(map_gpu(m2, va + 512 * KiB, 0, 128 * KiB, 0), NVRM_E_RANGE);	/* length past the end */
	CHECK_EQ(map_gpu(m2, va + 512 * KiB + 4096, 0, 0, 0), NVRM_E_INVAL);	/* va not page aligned */
	CHECK_EQ(map_gpu(m, va + 512 * KiB, 4096, 0, 0), NVRM_E_INVAL);		/* offset */
	CHECK_EQ(map_gpu(m, va + 512 * KiB, 0, 4096, 0), NVRM_E_INVAL);		/* length */
	/* a partial map: the second 64 KiB of m */
	CHECK_EQ(map_gpu(m, va + 512 * KiB, 64 * KiB, 64 * KiB, NVRM_MAP_READ_ONLY), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 3);
	/* the reservation is busy while it has mappings */
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_E_BUSY);
	/* unmapping */
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va + 4096), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_unmap_gpu(m2, va), NVRM_E_INVAL);	/* the address is m's */
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va), NVRM_E_INVAL);
	CHECK_EQ(map_gpu(m2, va, 0, 0, 0), NVRM_OK);	/* the range is free again */
	/* freeing an object takes its mappings with it */
	nvrm_mem_free(m);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 2);
	CHECK_EQ(bstats().gpu_maps, 2);
	nvrm_mem_free(m2);
	CHECK_EQ(bstats().gpu_maps, 0);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	/* injected failure and allocation failures */
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 64 * KiB);
	va = reserve(cl, 1 * MiB, 0, 0);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_MAP_GPU, 1);
	CHECK_EQ(map_gpu(m, va, 0, 0, 0), NVRM_E_RM);
	for (n = 1; n < 10; n++) {
		fail_calloc_at(n);
		if (map_gpu(m, va, 0, 0, 0) == NVRM_OK) {
			fail_calloc_at(0);
			break;
		}
		fail_calloc_at(0);
		stats_get(cl, &st);
		CHECK_EQ(st.live_gpu_maps, 0);
		CHECK_EQ(bstats().gpu_maps, 0);
	}
	CHECK(n > 1 && n < 10);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
	expect_clean("map gpu");
}

/* ---- the software GPU ---------------------------------------------------- */

static void
test_gpu_model(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	uint64_t va;
	uint8_t buf[64], zero[64];
	int rc;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 64 * KiB, 0);
	va = reserve(cl, 1 * MiB, 0, 0);
	CHECK_EQ(map_gpu(m, va + 64 * KiB, 0, 0, 0), NVRM_OK);
	fill(buf, sizeof(buf), 1);
	/* through the mapping: the GPU writes, the GPU reads */
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 64 * KiB + 10, buf, 64, 1), 0);
	memset(zero, 0, sizeof(zero));
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 64 * KiB + 10, zero, 64, 0), 0);
	CHECK(memcmp(buf, zero, 64) == 0);
	/* a hole in an ordinary reservation faults, before and after the mapping */
	CHECK_EQ(nvrm_fake_gpu_access(cl, va, zero, 4, 0), NVRM_FAKE_FAULT_UNMAPPED);
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 128 * KiB, zero, 4, 1), NVRM_FAKE_FAULT_UNMAPPED);
	/* an access that starts mapped and runs into the hole faults */
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 128 * KiB - 8, buf, 64, 0), NVRM_FAKE_FAULT_UNMAPPED);
	/* outside every reservation faults */
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 4 * MiB, zero, 4, 0), NVRM_FAKE_FAULT_UNMAPPED);
	CHECK_EQ(nvrm_fake_gpu_access(cl, 0x10, zero, 4, 0), NVRM_FAKE_FAULT_UNMAPPED);
	/* zero length is nothing */
	CHECK_EQ(nvrm_fake_gpu_access(cl, 0x10, zero, 0, 0), 0);
	nvrm_mem_free(m);
	/* a read-only mapping refuses a GPU write and still reads */
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0);
	CHECK_EQ(map_gpu(m, va, 0, 0, NVRM_MAP_READ_ONLY), NVRM_OK);
	rc = nvrm_fake_gpu_access(cl, va, buf, 4, 1);
	CHECK_EQ(rc, NVRM_FAKE_FAULT_READONLY);
	CHECK_EQ(nvrm_fake_gpu_access(cl, va, buf, 4, 0), 0);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
}

/* ---- sparse -------------------------------------------------------------- */

static void
test_sparse(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_gpu_map_params gp;
	uint64_t va, o;
	uint8_t buf[256], back[256];
	unsigned i;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	/* a 1 GiB sparse range with four 64 KiB pieces of one object in it */
	va = reserve(cl, 1ULL << 30, NVRM_VA_SPARSE, 0);
	m = alloc_mem(cl, NVRM_MEM_VRAM, 256 * KiB, 64 * KiB);
	for (i = 0; i < 4; i++) {
		gp = (nvrm_gpu_map_params){ 0, 0, va + (i * 10 + 1) * 64 * KiB * 16,
		    i * 64 * KiB, 64 * KiB };
		CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_OK);
	}
	/* each piece holds its own bytes */
	for (i = 0; i < 4; i++) {
		o = va + (i * 10 + 1) * 64 * KiB * 16;
		fill(buf, sizeof(buf), 10 + i);
		CHECK_EQ(nvrm_fake_gpu_access(cl, o + 100, buf, sizeof(buf), 1), 0);
	}
	for (i = 0; i < 4; i++) {
		o = va + (i * 10 + 1) * 64 * KiB * 16;
		fill(buf, sizeof(buf), 10 + i);
		CHECK_EQ(nvrm_fake_gpu_access(cl, o + 100, back, sizeof(back), 0), 0);
		CHECK(memcmp(buf, back, sizeof(buf)) == 0);
	}
	/* a hole reads as zero, whatever was in the buffer, and is not touched by a write */
	memset(back, 0xee, sizeof(back));
	CHECK_EQ(nvrm_fake_gpu_access(cl, va, back, sizeof(back), 0), 0);
	for (i = 0; i < sizeof(back); i++)
		if (back[i] != 0)
			break;
	CHECK_EQ(i, sizeof(back));
	memset(buf, 0x99, sizeof(buf));
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 7 * MiB, buf, sizeof(buf), 1), 0);
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 7 * MiB, back, sizeof(back), 0), 0);
	CHECK_EQ(back[0], 0);
	/* one access that starts in a hole and runs into the first piece:
	 * the hole part reads as zeros, the piece part as the bytes written */
	o = va + 64 * KiB * 16;		/* the first piece */
	{
		uint8_t span[3 * 4096], want[256];

		fill(want, sizeof(want), 10);
		memset(span, 0xee, sizeof(span));
		CHECK_EQ(nvrm_fake_gpu_access(cl, o - 4096, span, sizeof(span), 0), 0);
		for (i = 0; i < 4096; i++)
			if (span[i] != 0)
				break;
		CHECK_EQ(i, 4096);
		CHECK(memcmp(span + 4096 + 100, want, sizeof(want)) == 0);
	}
	/* sparse stops at the end of the reservation */
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + (1ULL << 30) - 8, back, 64, 0), NVRM_FAKE_FAULT_UNMAPPED);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
	expect_clean("sparse");
}

/* ---- CPU mappings and the memory attribute rule -------------------------- */

static int capmode;

static int
hook_capmode(void)
{
	return (capmode);
}

static void
test_cpu_map_descriptor_and_backend_failures(nvrm_client *cl)
{
	nvrm_mem *m, *m2, *m3;
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_client_stats st = { sizeof(st) };
	void *addr;
	int n;

	/* two descriptors were pre-opened (map_slots 2): a third mapping is opened on
	 * demand when the process is not in capability mode, and refused when it is.
	 * The two mappings are of system memory, so they took the control-device
	 * descriptors; the device-node ones are all left, and the export one. */
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	m2 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	m3 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m2, NVRM_CPU_READ, &addr), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.spare_descriptors, 3);	/* the export one and the two of the node */
	CHECK_EQ(nvrm_mem_map_cpu(m3, NVRM_CPU_READ, &addr), NVRM_OK);	/* opened on demand */
	nvrm_mem_unmap_cpu(m3);
	capmode = 1;
	nvrm_capmode_hook = hook_capmode;
	CHECK_EQ(nvrm_mem_map_cpu(m3, NVRM_CPU_READ, &addr), NVRM_E_NOSLOT);
	CHECK(strstr(nvrm_client_errmsg(cl), "raise nvrm_open_opts.map_slots") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "capability mode") != NULL);
	capmode = 0;
	nvrm_capmode_hook = NULL;
	nvrm_mem_free(m);
	nvrm_mem_free(m2);
	nvrm_mem_free(m3);

	/* a failed mapping consumes its descriptor and leaves the object unmapped */
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_MAP_CPU, 1);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_E_RM);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mapped, 0);
	nvrm_mem_free(m);
	nvrm_client_close(cl);

	/* the same with an on-demand descriptor that cannot be opened */
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_OK);
	nvrm_mem_unmap_cpu(m);			/* the descriptor is gone: single use */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_DESC, 1);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_E_RM);
	nvrm_mem_free(m);
	nvrm_client_close(cl);

	/* the fake's own mmap can fail: with the address space limited */
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	{
		struct rlimit old, lim;
		struct kinfo_proc kp;
		size_t len = sizeof(kp);
		int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };

		m = alloc_mem(cl, NVRM_MEM_SYSMEM, 128 * MiB, 0);
		CHECK_EQ(sysctl(mib, 4, &kp, &len, NULL, 0), 0);
		getrlimit(RLIMIT_AS, &old);
		lim = old;
		lim.rlim_cur = kp.ki_size + 2 * MiB;
		CHECK_EQ(setrlimit(RLIMIT_AS, &lim), 0);
		n = nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr);
		setrlimit(RLIMIT_AS, &old);
		CHECK_EQ(n, NVRM_E_IO);
		CHECK(strstr(nvrm_client_errmsg(cl), "mmap failed") != NULL);
		nvrm_mem_free(m);
	}
	nvrm_client_close(cl);
	/* a descriptor the fake cannot limit */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_LIMIT, 1);
	{
		nvrm_open_opts o = { 0, NVRM_OPEN_ALLOW_MAP, 1, 1 };
		char err[100];

		CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
		    sizeof(err)), NVRM_E_CAPSICUM);
	}
}

static void
test_cpu_map(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_client_stats st = { sizeof(st) };
	void *addr, *addr2;
	uint8_t buf[4096], back[4096];
	uint64_t va;

	setup("discrete", "amd64");
	/* the default client refuses */
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 8192, 0);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_E_DENIED);
	CHECK(strstr(nvrm_client_errmsg(cl), "NVRM_OPEN_ALLOW_MAP") != NULL);
	CHECK_EQ(nvrm_mem_read(m, 0, buf, 4), NVRM_E_INVAL);	/* not mapped */
	nvrm_mem_free(m);
	nvrm_client_close(cl);

	cl = open_client(NVRM_OPEN_ALLOW_MAP, 2, 1);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 8192, 0);
	/* protection errors, then a mapping */
	CHECK_EQ(nvrm_mem_map_cpu(m, 0, &addr), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_map_cpu(m, 8, &addr), NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &addr), NVRM_OK);
	CHECK(addr != NULL);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mapped, 1);
	/* a second mapping of the same object is allowed */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr2), NVRM_OK);
	CHECK(addr2 != addr);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mapped, 1);
	CHECK_EQ(mi.cpu_mappings, 2);
	stats_get(cl, &st);
	CHECK_EQ(st.live_cpu_maps, 2);
	/* the accessors: bounds, and the bytes arrive */
	fill(buf, sizeof(buf), 3);
	CHECK_EQ(nvrm_mem_write(m, 5, buf, 4096), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(m, 5, back, 4096), NVRM_OK);
	CHECK(memcmp(buf, back, 4096) == 0);
	CHECK(memcmp((char *)addr + 5, buf, 4096) == 0);	/* a raw pointer sees them too */
	CHECK_EQ(nvrm_mem_write(m, 8192, buf, 1), NVRM_E_RANGE);
	CHECK_EQ(nvrm_mem_write(m, 8190, buf, 3), NVRM_E_RANGE);
	CHECK_EQ(nvrm_mem_write(m, UINT64_MAX, buf, 1), NVRM_E_RANGE);
	CHECK_EQ(nvrm_mem_read(m, 8191, back, 1), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(m, 8192, back, 0), NVRM_OK);
	/* the GPU sees what the CPU wrote */
	va = reserve(cl, 1 * MiB, 0, 0);
	CHECK_EQ(map_gpu(m, va, 0, 0, 0), NVRM_OK);
	CHECK_EQ(nvrm_fake_gpu_access(cl, va + 5, back, 4096, 0), 0);
	CHECK(memcmp(buf, back, 4096) == 0);
	/* the unmap removes every mapping of the object */
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_E_INVAL);
	stats_get(cl, &st);
	CHECK_EQ(st.live_cpu_maps, 0);
	/* a read-only mapping refuses the write accessor, a write-only the read */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_OK);
	CHECK_EQ(nvrm_mem_write(m, 0, buf, 1), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_read(m, 0, back, 1), NVRM_OK);
	nvrm_mem_unmap_cpu(m);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_WRITE, &addr), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(m, 0, back, 1), NVRM_E_DENIED);
	nvrm_mem_free(m);	/* freed while mapped: the mapping and the GPU map go too */
	stats_get(cl, &st);
	CHECK_EQ(st.live_cpu_maps, 0);
	CHECK_EQ(st.live_gpu_maps, 0);

	test_cpu_map_descriptor_and_backend_failures(cl);
	teardown();
	expect_clean("cpu map");
}

static int refuse;
