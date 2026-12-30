/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_gap_cases.h - the fake memory backend refuses the release of
 * memory, of a GPU mapping and of address space while a live channel of the
 * client has an unfinished point (NVRM_FAKE_FAIL=freebusy); a reservation
 * below a limit is refused in the core when nothing fits below it and when
 * the backend placed it above; and the fake places a limited reservation top
 * down below its limit (NVRM_FAKE_VA_PLACEMENT=high).  Included by
 * mem_test.c, in order; not a file of its own.
 */

enum { GAP_PUSH_BYTES = 4096, GAP_BIG = 1 << 20, GAP_LIMIT_SHIFT = 40,
    GAP_WINDOW_FILL = 16 };

/* A mapped page of memory with a reservation of its own. */
static nvrm_mem *
gap_mapped(nvrm_client *cl, uint64_t *va)
{
	nvrm_mem *m = alloc_mem(cl, NVRM_MEM_SYSMEM, GAP_PUSH_BYTES, 0);
	nvrm_gpu_map_params gp = { 0 };

	*va = reserve(cl, GAP_PUSH_BYTES, 0, 0);
	gp.va = *va;
	gp.length = GAP_PUSH_BYTES;
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_OK);
	return (m);
}

static nvrm_reserve *
gap_reserve_of(nvrm_client *cl, uint64_t va)
{
	nvrm_reserve *r;

	for (r = cl->reserves; r != NULL && r->va != va; r = r->next)
		;
	return (r);
}

static void
test_fake_refuses_busy_release(void)
{
	nvrm_submit_result sr = { .size = sizeof(sr) };
	nvrm_chan_params cp = { .engines = NVRM_ENG_COPY, .entries = 8 };
	uint64_t push_va, va;
	nvrm_gp_entry e;
	nvrm_client *cl;
	nvrm_chan *ch = NULL;
	nvrm_mem *push, *m;
	nvrm_reserve *r;
	char err[200];
	uint64_t before;

	setenv("NVRM_FAKE_FAIL", "freebusy", 1);
	setup("discrete", "amd64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 0, 0);
	nvrm_fake_chan_manual(1);
	CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
	push = gap_mapped(cl, &push_va);
	m = gap_mapped(cl, &va);
	r = gap_reserve_of(cl, va);
	CHECK(r != NULL);
	e = (nvrm_gp_entry){ .va = push_va, .dwords = 1 };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &sr), NVRM_OK);
	before = nvrm_fake_busy_releases();
	/* the drain bypassed: each operation of the fake refuses and counts */
	CHECK_EQ(nvrm_fake_mem_ops.mem_free(m->b, 1, err, sizeof(err)), NVRM_E_BUSY);
	CHECK(strstr(err, "free of memory") != NULL);
	CHECK_EQ(nvrm_fake_mem_ops.unmap_gpu(m->b, r->b, va, GAP_PUSH_BYTES, 1,
	    err, sizeof(err)), NVRM_E_BUSY);
	CHECK(strstr(err, "unmap of memory") != NULL);
	CHECK_EQ(nvrm_fake_mem_ops.va_release(r->b, 1, err, sizeof(err)), NVRM_E_BUSY);
	CHECK(strstr(err, "release of address space") != NULL);
	CHECK_EQ(nvrm_fake_busy_releases(), before + 3);
	unsetenv("NVRM_FAKE_FAIL");
	nvrm_fake_chan_manual(0);
	nvrm_chan_destroy(ch);
	nvrm_client_close(cl);
	teardown();
}

/* A reservation that must lie below a limit: nothing fits below it (the core
 * refuses and the space is as it was), the backend places it above it (the
 * reservation is given back and refused, never kept), and one that fits is
 * placed below. */
static int
gap_places_above(nvrm_bclient *bc, const struct nvrm_va_req *req,
    nvrm_bres **rp, uint64_t *vap, char *err, size_t errlen)
{
	int rc = nvrm_fake_mem_ops.va_reserve(bc, req, rp, vap, err, errlen);

	if (rc == NVRM_OK)
		*vap = req->limit + GAP_BIG;
	return (rc);
}

static int
gap_places_short(nvrm_bclient *bc, const struct nvrm_va_req *req,
    nvrm_bres **rp, uint64_t *vap, char *err, size_t errlen)
{
	int rc = nvrm_fake_mem_ops.va_reserve(bc, req, rp, vap, err, errlen);

	if (rc == NVRM_OK)
		*vap = req->limit - GAP_PUSH_BYTES;	/* inside, and too near the end */
	return (rc);
}

static void
test_reserve_below(void)
{
	nvrm_va_params p = { .bytes = GAP_BIG };
	nvrm_vaspace_info vi = { sizeof(vi) };
	nvrm_mem_ops ops;
	const nvrm_mem_ops *saved;
	uint64_t free0, first, va = 0;
	nvrm_client *cl;

	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	nvrm_vaspace_info_get(cl, &vi);
	free0 = vi.free_bytes;
	/* nothing fits below a limit smaller than the request */
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, GAP_PUSH_BYTES, &va), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "bytes below 0x1000") != NULL);
	nvrm_vaspace_info_get(cl, &vi);
	CHECK_EQ(vi.free_bytes, free0);
	/* one that fits is placed below the limit */
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, 1ULL << GAP_LIMIT_SHIFT, &va), NVRM_OK);
	CHECK(va + GAP_BIG <= 1ULL << GAP_LIMIT_SHIFT);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	/* a backend that places it above the limit: refused, given back */
	ops = *cl->mops;
	ops.va_reserve = gap_places_above;
	saved = cl->mops;
	cl->mops = &ops;
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, 1ULL << GAP_LIMIT_SHIFT, &va),
	    NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "not below") != NULL);
	cl->mops = saved;
	/* placed below the limit but with no room before it */
	ops.va_reserve = gap_places_short;
	cl->mops = &ops;
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, 1ULL << GAP_LIMIT_SHIFT, &va),
	    NVRM_E_RANGE);
	cl->mops = saved;
	nvrm_vaspace_info_get(cl, &vi);
	CHECK_EQ(vi.free_bytes, free0);
	/* the core's own first fit is below the limit but the request does not
	 * fit before it */
	CHECK_EQ(nvrm_va_reserve(cl, &p, &first), NVRM_OK);
	CHECK_EQ(nvrm_va_release(cl, first), NVRM_OK);
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, first + GAP_PUSH_BYTES, &va),
	    NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "free range") != NULL);
	nvrm_client_close(cl);
	teardown();
}

/* NVRM_FAKE_VA_PLACEMENT=high: top down from the end of the space; with a
 * limit, top down below it; when the limit leaves no room the request keeps
 * the address the core gave. */
static void
test_fake_high_placement(void)
{
	nvrm_va_params p = { .bytes = GAP_BIG };
	uint64_t limit = 1ULL << GAP_LIMIT_SHIFT, first = 0, second = 0, top = 0;
	uint64_t small = 0, fill = 0;
	unsigned i;
	nvrm_client *cl;

	setenv("NVRM_FAKE_VA_PLACEMENT", "high", 1);
	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	/* the low window of the client takes the reservations of this limit
	 * while it has room (at addresses the library chooses and the RM
	 * keeps); the placement of the RM is shown once it is full */
	for (i = 0; i < GAP_WINDOW_FILL; i++)
		CHECK_EQ(nvrm_va_reserve_below(cl, &p, limit, &fill), NVRM_OK);
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, limit, &first), NVRM_OK);
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, limit, &second), NVRM_OK);
	CHECK(first < limit && second < first);
	CHECK_EQ(first % (2 * GAP_BIG), 0);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &top), NVRM_OK);
	CHECK(top > limit);
	/* the cursor of the limited reservations is below the first limit: a
	 * later, smaller limit is not honoured by the backend, and the core
	 * gives the reservation back */
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, 2 * GAP_BIG, &small), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "not below") != NULL);
	nvrm_client_close(cl);
	/* a limit with no room for the request and its alignment: the request
	 * keeps the address the core gave, which is below the limit */
	cl = open_client(0, 0, 0);
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, 2 * GAP_BIG, &small), NVRM_OK);
	CHECK(small + GAP_BIG <= 2 * GAP_BIG);
	nvrm_client_close(cl);
	teardown();
	/* any other value is the default placement */
	setenv("NVRM_FAKE_VA_PLACEMENT", "low", 1);
	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	CHECK_EQ(nvrm_va_reserve(cl, &p, &top), NVRM_OK);
	CHECK(top < limit);
	unsetenv("NVRM_FAKE_VA_PLACEMENT");
	nvrm_client_close(cl);
	teardown();
}

/* The child of a fork has one thread, and a lock another thread of the parent
 * held at the fork is never released there: the fork handler makes the locks
 * of the live clients new.  Here this thread holds the channel list and the
 * message lock when the seam runs the handler; a second take of them (which
 * would never return on the old locks) goes through.  The time limit turns a
 * hang into a failure. */
enum { GAP_FORK_SECONDS = 10 };

static void
test_fork_handler_renews_locks(void)
{
	nvrm_client *cl;

	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	(void)pthread_rwlock_wrlock(&cl->chanlist);
	(void)pthread_mutex_lock(&cl->errlock);
	nvrm_owner_fork_seam();
	(void)alarm(GAP_FORK_SECONDS);
	CHECK_EQ(pthread_rwlock_trywrlock(&cl->chanlist), 0);
	(void)alarm(0);
	(void)pthread_rwlock_unlock(&cl->chanlist);
	CHECK_EQ(pthread_mutex_trylock(&cl->errlock), 0);
	(void)pthread_mutex_unlock(&cl->errlock);
	nvrm_client_close(cl);
	teardown();
}
