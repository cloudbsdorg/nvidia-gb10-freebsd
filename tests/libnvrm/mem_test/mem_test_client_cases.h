/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_client_cases.h - 4 test cases: client_open_failures, client_open, client_independent, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

static int
map_gpu(nvrm_mem *m, uint64_t va, uint64_t off, uint64_t len, uint32_t flags)
{
	nvrm_gpu_map_params p = { 0, flags, va, off, len };

	return (nvrm_mem_map_gpu(m, &p));
}

static void
fill(uint8_t *b, size_t n, unsigned seed)
{
	size_t i;

	for (i = 0; i < n; i++)
		b[i] = (uint8_t)((i * 131 + seed) ^ (i >> 8));
}

static void
expect_clean(const char *what)
{
	nvrm_fake_mem_stats st = bstats();
	unsigned lk = leaked() - leaked_base;

	if (st.clients != 0 || st.objects != 0 || st.reservations != 0 ||
	    st.gpu_maps != 0 || lk != 0)
		printf("FAIL leak after %s: %u clients, %u objects, %u "
		    "reservations, %u GPU mappings, %u leaked objects\n", what,
		    st.clients, st.objects, st.reservations, st.gpu_maps, lk);
	CHECK_EQ(st.clients, 0);
	CHECK_EQ(st.objects, 0);
	CHECK_EQ(st.reservations, 0);
	CHECK_EQ(st.gpu_maps, 0);
	CHECK_EQ(lk, 0);
}

/* ---- the client ---------------------------------------------------------- */

static void
test_client_open_failures(nvrm_device *d)
{
	nvrm_open_opts o;
	nvrm_client *cl;
	char err[200];
	int n;

	/* each injected failure of the open leaves nothing behind */
	for (n = NVRM_FAKE_OP_CLIENT_OPEN; n <= NVRM_FAKE_OP_DESC; n++) {
		nvrm_fake_mem_fail(n, 1);
		cl = NULL;
		o = (nvrm_open_opts){ 0, NVRM_OPEN_ALLOW_MAP, 2, 2 };
		CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_E_RM);
		CHECK(cl == NULL);
		CHECK(strstr(err, "injected") != NULL);
		expect_clean("injected open");
	}
	/* the export descriptors fail after the mapping ones: both pools unwind */
	nvrm_fake_mem_fail(NVRM_FAKE_OP_DESC, 3);
	o = (nvrm_open_opts){ 0, NVRM_OPEN_ALLOW_MAP, 2, 2 };
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_E_RM);
	expect_clean("late injected");
	nvrm_fake_mem_fail(NVRM_FAKE_OP_LIMIT, 1);
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_E_CAPSICUM);
	expect_clean("limit failed");
	nvrm_fake_mem_fail_clear();

	/* allocation failures: every nth allocation in turn */
	for (n = 1; n < 60; n++) {
		o = (nvrm_open_opts){ 0, NVRM_OPEN_ALLOW_MAP, 9, 1 };
		cl = NULL;
		fail_calloc_at(n);
		if (nvrm_client_open(d, &o, &cl, err, sizeof(err)) == NVRM_OK) {
			fail_calloc_at(0);
			nvrm_client_close(cl);
			break;
		}
		fail_calloc_at(0);
		CHECK(cl == NULL);
		expect_clean("oom open");
	}
	CHECK(n > 5 && n < 60);
}

static void
test_client_open(void)
{
	nvrm_open_opts o;
	nvrm_client *cl = NULL;
	nvrm_client_stats st;
	nvrm_vaspace_info vi;
	char err[200];
	nvrm_device *d;

	setup("discrete", NULL);
	d = nvrm_device_get(ctx, 0);
	/* defaults: no mapping descriptors, the default export ones */
	CHECK_EQ(nvrm_client_open(d, NULL, &cl, err, sizeof(err)), NVRM_OK);
	st.size = sizeof(st);
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.spare_descriptors, NVRM_EXPORT_SLOTS_DEFAULT);
	/* an output structure takes 0 or its size, like the input ones; a
	 * wrong size says so in the message, and the next good call clears it */
	st.size = 3;
	CHECK_EQ(stats_get(cl, &st), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "nvrm_client_stats.size") != NULL);
	st.size = 0;
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.size, sizeof(st));
	CHECK_STR(nvrm_client_errmsg(cl), "");
	vi.size = 0;
	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_OK);
	CHECK_EQ(vi.size, sizeof(vi));
	CHECK(vi.base > 0 && vi.end > vi.base);
	CHECK_EQ(vi.free_bytes, vi.end - vi.base);
	vi.size = 1;
	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "nvrm_vaspace_info.size") != NULL);
	vi.size = sizeof(vi);
	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_OK);
	CHECK_STR(nvrm_client_errmsg(cl), "");
	nvrm_client_close(cl);
	nvrm_client_close(NULL);
	/* the opt-in brings the mapping descriptors */
	o = (nvrm_open_opts){ sizeof(o), NVRM_OPEN_ALLOW_MAP, 0, 2 };
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.spare_descriptors, NVRM_MAP_SLOTS_DEFAULT * 2 + 2);
	nvrm_client_close(cl);
	st.size = sizeof(st);
	o = (nvrm_open_opts){ 0, NVRM_OPEN_ALLOW_MAP, 3, 0 };
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.spare_descriptors, 3 * 2 + NVRM_EXPORT_SLOTS_DEFAULT);
	nvrm_client_close(cl);
	/* a pool bigger than one growth step (8 descriptors) */
	o = (nvrm_open_opts){ 0, NVRM_OPEN_ALLOW_MAP, 20, 0 };
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_OK);
	nvrm_client_close(cl);
	expect_clean("open");

	/* refusals, each with a message and no client */
	cl = (nvrm_client *)1;
	o = (nvrm_open_opts){ 12345, 0, 0, 0 };
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_E_INVAL);
	CHECK(cl == NULL && strstr(err, "another version") != NULL);
	o = (nvrm_open_opts){ 0, 0x80, 0, 0 };
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_E_INVAL);
	CHECK(strstr(err, "unknown open flags") != NULL);
	o = (nvrm_open_opts){ 0, 0, NVRM_SLOTS_MAX + 1, 0 };
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_E_INVAL);
	CHECK(strstr(err, "map_slots is 1025, above the limit of 1024") != NULL);
	o = (nvrm_open_opts){ 0, 0, 0, NVRM_SLOTS_MAX + 1 };
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, sizeof(err)), NVRM_E_INVAL);
	CHECK(strstr(err, "export_slots is 1025") != NULL);
	CHECK_EQ(nvrm_client_open(d, &o, &cl, NULL, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_client_open(d, &o, &cl, err, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_client_open(d, NULL, &cl, NULL, 0), NVRM_OK);
	nvrm_client_close(cl);

	/* a client is alive from its open to its close; a pointer that is
	 * not one never is */
	CHECK_EQ(nvrm_client_open(d, NULL, &cl, err, sizeof(err)), NVRM_OK);
	CHECK(nvrm_client_is_live(cl));
	CHECK(!nvrm_client_is_live(NULL));
	{
		const nvrm_client *gone = cl;

		nvrm_client_close(cl);
		CHECK(!nvrm_client_is_live(gone));
	}
	/* a reservation the RM refuses to release when the client closes:
	 * the refusal is counted and the record goes with the client */
	CHECK_EQ(nvrm_client_open(d, NULL, &cl, err, sizeof(err)), NVRM_OK);
	(void)reserve(cl, 1 * MiB, 0, 0);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_VA_RELEASE, 1);
	nvrm_client_close(cl);
	nvrm_fake_mem_fail_clear();
	/* forgetting nothing is nothing (the channel tests forget real
	 * records, after the backend client closed) */
	nvrm_fake_mem_ops.mem_forget(NULL);

	test_client_open_failures(d);
	teardown();
}

/* A backend whose VA space comes back empty. */
static int
emptyva_open(nvrm_backend *be, nvrm_gpu *g, const nvrm_open_cfg *cfg,
    nvrm_bclient **bc, nvrm_vainfo *va, char *err, size_t errlen)
{
	int rc = nvrm_fake_mem_ops.client_open(be, g, cfg, bc, va, err, errlen);

	va->end = va->base;
	return (rc);
}

/* the same client after the context that listed it is closed, a backend
 * whose VA space is empty, and a backend with no memory support */
static void
test_client_independent(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	char err[200];
	static const nvrm_backend_ops nomem = { .name = "nomem", .score = -1 };
	static nvrm_mem_ops emptyva_mem;
	static nvrm_backend_ops emptyva;
	nvrm_ctx fake_ctx;
	nvrm_device dev;

	setup("discrete", NULL);
	cl = open_client(0, 0, 0);
	nvrm_close(ctx);
	ctx = NULL;
	/* the page sizes the client checks against are its own copy */
	m = alloc_mem(cl, NVRM_MEM_VRAM, 128 * KiB, 64 * KiB);
	CHECK(m != NULL);
	nvrm_mem_free(m);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK(m != NULL);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	expect_clean("independent");

	/* an empty VA space is a range error, not out of memory */
	setup("discrete", NULL);
	emptyva = *nvrm_device_get(ctx, 0)->ctx->ops;
	emptyva_mem = *emptyva.mem;
	emptyva_mem.client_open = emptyva_open;
	emptyva.mem = &emptyva_mem;
	memset(&fake_ctx, 0, sizeof(fake_ctx));
	memset(&dev, 0, sizeof(dev));
	fake_ctx.ops = &emptyva;
	fake_ctx.be = nvrm_device_get(ctx, 0)->ctx->be;
	dev = *nvrm_device_get(ctx, 0);
	dev.ctx = &fake_ctx;
	CHECK_EQ(nvrm_client_open(&dev, NULL, &cl, err, sizeof(err)), NVRM_E_RANGE);
	CHECK(cl == NULL && strstr(err, "empty VA space") != NULL);
	teardown();
	expect_clean("empty VA");

	memset(&fake_ctx, 0, sizeof(fake_ctx));
	memset(&dev, 0, sizeof(dev));
	fake_ctx.ops = &nomem;
	dev.ctx = &fake_ctx;
	cl = (nvrm_client *)1;
	CHECK_EQ(nvrm_client_open(&dev, NULL, &cl, err, sizeof(err)), NVRM_E_NOTSUP);
	CHECK(cl == NULL);
}

/* ---- VA reservations ----------------------------------------------------- */

static void
test_reserve_release_oom(nvrm_client *cl, uint64_t va2)
{
	uint64_t ra, rb, rc2;
	nvrm_va_params q;

	/* a release whose free-list node cannot be had: the RM side is
	 * released, and the addresses are lost to the allocator for good (never
	 * handed out twice), which the message says */
	nvrm_fake_inject_va_granule(4096);	/* blocks 4 KiB apart: a part whose granule is that */
	q = (nvrm_va_params){ 0, 0, 4096, 0, va2 + 1 * MiB };
	CHECK_EQ(nvrm_va_reserve(cl, &q, &ra), NVRM_OK);
	q.fixed = va2 + 1 * MiB + 4096;
	CHECK_EQ(nvrm_va_reserve(cl, &q, &rb), NVRM_OK);
	q.fixed = va2 + 1 * MiB + 8192;
	CHECK_EQ(nvrm_va_reserve(cl, &q, &rc2), NVRM_OK);
	fail_calloc_at(1);
	CHECK_EQ(nvrm_va_release(cl, rb), NVRM_E_NOMEM);
	fail_calloc_at(0);
	CHECK(strstr(nvrm_client_errmsg(cl), "lost to the allocator") != NULL);
	CHECK_EQ(nvrm_va_release(cl, rb), NVRM_E_INVAL);
	CHECK_EQ(nvrm_va_reserve(cl, &q, &rb), NVRM_E_RANGE);	/* q.fixed: rc2 */
	q.fixed = rb;
	CHECK_EQ(nvrm_va_reserve(cl, &q, &rb), NVRM_E_RANGE);
	CHECK_EQ(nvrm_va_release(cl, ra), NVRM_OK);
	CHECK_EQ(nvrm_va_release(cl, rc2), NVRM_OK);
	nvrm_fake_inject_va_granule(0);
}
