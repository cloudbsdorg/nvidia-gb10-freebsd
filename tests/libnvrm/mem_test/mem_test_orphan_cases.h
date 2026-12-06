/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_orphan_cases.h - 10 test cases: orphan_count, same_client_import, user_pages_twice, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

/* One child release on a shared object (exported, imported by a second
 * client) must not hide a leak of the owner's: the sweep counts the
 * references the child released against the references still held. */
static void
test_orphan_count(void)
{
	nvrm_client *a, *b;
	nvrm_mem *m, *im = NULL;
	nvrm_device *d;
	nvrm_open_opts oa = { 0, 0, 0, 1 };
	char err[200];
	int fd;

	setup("discrete", "amd64");
	d = nvrm_device_get(ctx, 0);
	CHECK_EQ(nvrm_client_open(d, &oa, &a, err, sizeof(err)), NVRM_OK);
	b = open_client(0, 0, 0);
	m = alloc_mem(a, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_OK);
	close(fd);
	nvrm_fake_mem_test_leak_ref(m->b);	/* the owner's leak */
	nvrm_getpid_hook = other_pid;
	nvrm_mem_free(im);			/* a child: its wrapper only */
	nvrm_getpid_hook = NULL;
	nvrm_mem_free(m);
	nvrm_client_close(a);
	nvrm_client_close(b);
	/* counted as a leak, and still gone from the live count */
	CHECK_EQ(leaked() - leaked_base, 1);
	CHECK_EQ(bstats().objects, 0);
	CHECK_EQ(bstats().clients, 0);
	teardown();
}

/* Two wrappers of one object in one client (an import of its own export):
 * a GPU map of one is not a map of the other. */
static void
test_same_client_import(void)
{
	nvrm_client *cl;
	nvrm_mem *m1, *m2 = NULL;
	uint64_t va;
	int fd;

	setup("discrete", "amd64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	va = reserve(cl, 1 * MiB, 0, 0);
	m1 = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_export_fd(m1, &fd), NVRM_OK);
	CHECK_EQ(nvrm_mem_import_fd(cl, fd, &m2), NVRM_OK);
	close(fd);
	CHECK_EQ(map_gpu(m1, va, 0, 0, 0), NVRM_OK);
	/* m2 has no map at m1's address, and m1's map is still there */
	CHECK(nvrm_mem_unmap_gpu(m2, va) != NVRM_OK);
	CHECK_EQ(bstats().gpu_maps, 1);
	/* m2 is not mapped: its refused free is seen and counted, for m2 only */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_FREE, 1);
	nvrm_mem_free(m2);
	CHECK_EQ(failed_releases(cl), 1);
	CHECK_EQ(bstats().gpu_maps, 1);
	CHECK_EQ(nvrm_mem_unmap_gpu(m1, va), NVRM_OK);
	CHECK_EQ(bstats().gpu_maps, 0);
	nvrm_mem_free(m1);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	nvrm_client_close(cl);
	teardown();
	expect_clean("same-client import");
}

/* The same user pages registered twice: a GPU map of one wrapper is not a
 * map of the other. */
static void
test_user_pages_twice(void)
{
	static char pages[65536] __attribute__((aligned(65536)));
	nvrm_client *cl;
	nvrm_mem *u1, *u2;
	uint64_t va;

	setup("discrete", "amd64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 1, 1);
	va = reserve(cl, 1 * MiB, 0, 0);
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &u1), NVRM_OK);
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &u2), NVRM_OK);
	CHECK_EQ(map_gpu(u1, va, 0, 0, 0), NVRM_OK);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_FREE, 1);
	nvrm_mem_free(u2);
	CHECK_EQ(failed_releases(cl), 1);
	CHECK_EQ(nvrm_mem_unmap_gpu(u1, va), NVRM_OK);
	nvrm_mem_free(u1);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	nvrm_client_close(cl);
	teardown();
	expect_clean("user pages twice");
}

static void
test_fork_generation(void)
{
	nvrm_client *cl;
	nvrm_mem *m = NULL;
	nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	(void)reserve(cl, 1 * MiB, 0, 0);	/* close drops this child record */
	nvrm_getpid_hook = this_pid;
	nvrm_owner_fork_seam();
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &m), NVRM_E_DENIED);
	CHECK(strstr(nvrm_client_errmsg(cl), "fork() child") != NULL);
	nvrm_getpid_hook = NULL;
	if (m != NULL)
		nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
	expect_clean("fork generation");
}

/* nvrm_client_stats grew (live_channels, channels_created) after NVRM_1.1: a
 * caller built against NVRM_1.1 passes the old size and gets only that much,
 * so the bytes after it stay as the caller left them. */
static void
test_stats_v11_size(void)
{
	const size_t v11 = offsetof(nvrm_client_stats, live_channels);
	union {
		nvrm_client_stats	st;
		unsigned char		raw[sizeof(nvrm_client_stats) + 16];
	} u;
	nvrm_client_stats full = { .size = sizeof(full) };
	nvrm_open_opts o = { sizeof(o), NVRM_OPEN_ALLOW_MAP, 0, 0 };
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_client *cl = NULL;
	nvrm_chan *ch = NULL;
	char err[200];
	size_t i;

	setup("discrete", NULL);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
	CHECK_EQ(stats_get(cl, &full), NVRM_OK);
	CHECK_EQ(full.live_channels, 1);
	CHECK_EQ(full.channels_created, 1);
	memset(&u, 0xcc, sizeof(u));
	u.st.size = (uint32_t)v11;
	CHECK_EQ(stats_get(cl, &u.st), NVRM_OK);
	CHECK_EQ(u.st.size, v11);
	CHECK(memcmp(&u.st.reserved, &full.reserved, v11 - sizeof(uint32_t)) ==
	    0);
	CHECK_EQ(u.st.live_mem, full.live_mem);
	CHECK_EQ(u.st.failed_releases, full.failed_releases);
	for (i = v11; i < sizeof(u.raw); i++)
		CHECK_EQ(u.raw[i], 0xcc);
	CHECK_STR(nvrm_client_errmsg(cl), "");
	/* size 0 is the whole structure: a caller that zero-inits the
	 * structure gets every member, the channel counts included */
	memset(&u, 0, sizeof(u));
	u.st.size = 0;
	CHECK_EQ(stats_get(cl, &u.st), NVRM_OK);
	CHECK_EQ(u.st.size, sizeof(u.st));
	CHECK_EQ(u.st.live_channels, 1);
	CHECK_EQ(u.st.channels_created, 1);
	u.st.size = (uint32_t)v11 + 8;
	CHECK_EQ(stats_get(cl, &u.st), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "NVRM_1.1 size") != NULL);
	nvrm_chan_destroy(ch);
	nvrm_client_close(cl);
	teardown();
}

/* Closing a client destroys the channels it still holds: the close loop. */
static void
test_close_with_channel(void)
{
	nvrm_open_opts o = { sizeof(o), NVRM_OPEN_ALLOW_MAP, 0, 0 };
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_client *cl = NULL;
	nvrm_chan *a = NULL, *b = NULL;
	char err[200];

	setup("discrete", NULL);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &cp, &a), NVRM_OK);
	CHECK_EQ(nvrm_chan_create(cl, &cp, &b), NVRM_OK);
	nvrm_client_close(cl);
	expect_clean("channel close");
	teardown();
}

/*
 * The backend places the reservation at another address (the RM places the
 * VA inside the VA space, the way NVIDIA's own kernel client has it done):
 * the address the backend is given is the address the caller gets, and the
 * core takes it.  A backend that places it outside the VA space cannot be
 * followed: the reservation goes back and the call fails.
 */
static void
test_va_placed(void)
{
	nvrm_va_params p = { 0, 0, 0x1000, 0, 0 };
	nvrm_client *cl;
	uint64_t va;
	unsigned live;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	live = bstats().reservations;
	/* the fake places the reservation at another address */
	nvrm_fake_mem_va_place(0x30000);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	CHECK_EQ(va, 0x30000);
	CHECK_EQ(bstats().reservations, live + 1);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	CHECK_EQ(bstats().reservations, live);
	/* the fake places it outside the VA space: the reservation goes back */
	nvrm_fake_mem_va_place(0x1000);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_E_RANGE);
	CHECK_EQ(bstats().reservations, live);
	CHECK(strstr(nvrm_client_errmsg(cl), "not in the VA space") != NULL);
	/* the refused call released the client's lock: the client works
	 * (a call that kept it would block here for good) */
	{
		nvrm_client_stats st = { sizeof(st) };

		CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	}
	nvrm_client_close(cl);
	teardown();
}

/*
 * A caller built against NVRM_1.3 passes the size of nvrm_mem_params up to
 * pte_kind: the members it does not have are 0, so the object has the
 * default page kind and no compression.  A size in between is refused.
 */
static void
test_alloc_v13_params(void)
{
	nvrm_mem_params p = { .kind = NVRM_MEM_SYSMEM, .bytes = 4096 };
	nvrm_mem_info mi = { .size = sizeof(mi) };
	nvrm_client *cl;
	nvrm_mem *m = NULL;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	p.size = offsetof(nvrm_mem_params, pte_kind);
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	CHECK_EQ(mi.pte_kind, NVRM_PTE_KIND_PITCH);
	CHECK_EQ(mi.compress_policy, NVRM_COMPRESS_NONE);
	nvrm_mem_free(m);
	p.size = offsetof(nvrm_mem_params, pte_kind) + 4;
	m = NULL;
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_E_INVAL);
	CHECK(m == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "NVRM_2.0 size") != NULL);
	nvrm_client_close(cl);
	teardown();
}

/*
 * A caller built against NVRM_2.0 has a structure that ends at pte_kind and
 * may leave size 0.  The library must not read the members past that size: the
 * bytes after the caller's structure are poisoned here (an out-of-range page
 * kind and compression), and a size of 0 must still allocate, with the
 * default page kind and no compression.  The same bytes in a structure that
 * says it has the grown members are refused, and the message names the
 * values the library accepts.
 */
static void
test_alloc_size_zero_is_old_structure(void)
{
	struct {
		nvrm_mem_params	p;
		uint32_t	pad;
	} buf;
	nvrm_mem_info mi = { .size = sizeof(mi) };
	nvrm_client *cl;
	nvrm_mem *m = NULL;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	memset(&buf, 0, sizeof(buf));
	buf.p.kind = NVRM_MEM_SYSMEM;
	buf.p.bytes = 4096;
	buf.p.pte_kind = 0xffffffffU;	/* what lies past a 2.0 structure */
	buf.p.compress = 0xffffffffU;
	buf.p.size = 0;
	CHECK_EQ(nvrm_mem_alloc(cl, &buf.p, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	CHECK_EQ(mi.pte_kind, NVRM_PTE_KIND_PITCH);
	CHECK_EQ(mi.compress_policy, NVRM_COMPRESS_NONE);
	nvrm_mem_free(m);
	m = NULL;
	buf.p.size = sizeof(buf.p);
	CHECK_EQ(nvrm_mem_alloc(cl, &buf.p, &m), NVRM_E_INVAL);
	CHECK(m == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "page kind 4294967295") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "(0 to 3)") != NULL);
	buf.p.pte_kind = NVRM_PTE_KIND_PITCH;
	CHECK_EQ(nvrm_mem_alloc(cl, &buf.p, &m), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "compression 4294967295") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "(0 to 2)") != NULL);
	nvrm_client_close(cl);
	teardown();
}

/* The message of one client survives the message of another on one thread. */
static void
test_errmsg_per_client(void)
{
	nvrm_mem_params bad = { .kind = 99, .bytes = 4096 };
	nvrm_mem *m = NULL;
	nvrm_client *a, *b;
	const char *ma, *mb;

	setup("discrete", NULL);
	a = open_client(0, 0, 0);
	b = open_client(0, 0, 0);
	CHECK_EQ(nvrm_mem_alloc(a, &bad, &m), NVRM_E_INVAL);
	bad.kind = NVRM_MEM_SYSMEM;
	bad.bytes = 0;
	CHECK_EQ(nvrm_mem_alloc(b, &bad, &m), NVRM_E_INVAL);
	ma = nvrm_client_errmsg(a);
	mb = nvrm_client_errmsg(b);
	CHECK(ma != mb);
	CHECK(strstr(ma, "the kind is not VRAM or SYSMEM") != NULL);
	CHECK(strstr(mb, "the size is zero") != NULL);
	nvrm_client_close(a);
	nvrm_client_close(b);
	teardown();
}

/*
 * The client's message belongs to the most recent call on the client, made by
 * any thread; what a thread gets from nvrm_client_errmsg() is a copy in a
 * buffer of its own (nvrm_client_errmsg(3)).  Thread A fails and reads; thread
 * B then succeeds and reads: B's line is empty (the most recent call
 * succeeded), A's copy is still the failure's (B did not touch A's buffer),
 * the two copies are two buffers, and A reading again gets the most recent
 * call's line, which is empty.
 */
typedef struct mline_arg {
	nvrm_client		*cl;
	pthread_barrier_t	*bar;
	const char		*seen;
	char			first[160];
} mline_arg;
