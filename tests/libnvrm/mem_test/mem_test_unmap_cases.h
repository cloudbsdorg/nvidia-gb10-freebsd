/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_unmap_cases.h - 8 test cases: unmap_gpu_range_partial, map_list, map_cpu_refused, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

/*
 * A mapping that only partly overlaps the range is removed in full: the
 * driver maps whole objects.  A range of one byte inside the mapping is
 * enough.
 */
static void
test_unmap_gpu_range_partial(nvrm_client *cl)
{
	nvrm_client_stats st = { sizeof(st) };
	nvrm_mem *m;
	uint64_t va;

	va = reserve(cl, 1 * MiB, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 8192, 0);
	CHECK_EQ(map_gpu(m, va, 0, 0, 0), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 1);
	/* one byte, one byte into the mapping */
	CHECK_EQ(nvrm_mem_unmap_gpu_range(cl, va + 1, 1), NVRM_OK);
	stats_get(cl, &st);
	CHECK_EQ(st.live_gpu_maps, 0);
	nvrm_mem_free(m);
}

/* More mappings: the list of the mappings is walked. */
static void
test_map_list(nvrm_mem *m)
{
	nvrm_mem_info mi = { sizeof(mi) };
	void *addr3, *addr4, *addr5;

	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr3), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr4), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr5), NVRM_OK);
	nvrm_mem_info_get(m, &mi);
	CHECK_EQ(mi.cpu_mappings, 3);
	/* the second mapping is found by walking the list */
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, (uint64_t)(uintptr_t)addr4), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, (uint64_t)(uintptr_t)addr4),
	    NVRM_E_INVAL);
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, (uint64_t)(uintptr_t)addr3), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_cpu_at(m, (uint64_t)(uintptr_t)addr5), NVRM_OK);
}

/* A fixed address that is too high, and the record of the mapping that
 * cannot be made: the mapping is given back. */
static void
test_map_cpu_refused(nvrm_client *cl, nvrm_mem *m)
{
	nvrm_cpu_map_params mp = { sizeof(mp) };
	nvrm_client_stats st = { sizeof(st) };
	void *addr, *fixed;

	/* a fixed address that is too high */
	mp.prot = NVRM_CPU_READ | NVRM_CPU_WRITE;
	mp.fixed = UINT64_MAX - 4095;
	CHECK_EQ(nvrm_mem_map_cpu_at(m, &mp, &fixed), NVRM_E_INVAL);
	mp.fixed = 0;

	/* the record of the mapping cannot be made: the mapping is given back */
	calloc_calls = 0;
	fail_calloc_at(1);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &addr), NVRM_E_NOMEM);
	fail_calloc_at(0);
	stats_get(cl, &st);
	CHECK_EQ(st.live_cpu_maps, 0);
}

/* The page kind and the compression of an allocation. */
static void
test_alloc_page_kind(nvrm_client *cl)
{
	nvrm_mem_params p = { sizeof(p) };
	nvrm_mem_info mi = { sizeof(mi) };
	nvrm_mem *m2;

	p.kind = NVRM_MEM_SYSMEM;
	p.bytes = 4096;
	p.pte_kind = NVRM_PTE_KIND_BLOCK_LINEAR;
	p.compress = NVRM_COMPRESS_ANY;
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m2), NVRM_OK);
	nvrm_mem_info_get(m2, &mi);
	CHECK_EQ(mi.pte_kind, NVRM_PTE_KIND_BLOCK_LINEAR);
	CHECK_EQ(mi.compress_policy, NVRM_COMPRESS_ANY);
	CHECK(mi.handle != 0);
	nvrm_mem_free(m2);
	/* the default page kind is the pitch layout the object really has */
	p.pte_kind = NVRM_PTE_KIND_DEFAULT;
	p.compress = NVRM_COMPRESS_NONE;
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m2), NVRM_OK);
	nvrm_mem_info_get(m2, &mi);
	CHECK_EQ(mi.pte_kind, NVRM_PTE_KIND_PITCH);
	CHECK_EQ(mi.compress_policy, NVRM_COMPRESS_NONE);
	nvrm_mem_free(m2);
	/* registered pages have no page kind and no compression of their own */
	{
		static char pages[65536] __attribute__((aligned(65536)));

		CHECK_EQ(nvrm_mem_register_user(cl, pages, sizeof(pages), &m2),
		    NVRM_OK);
		nvrm_mem_info_get(m2, &mi);
		CHECK_EQ(mi.pte_kind, NVRM_PTE_KIND_DEFAULT);
		CHECK_EQ(mi.compress_policy, NVRM_COMPRESS_NONE);
		nvrm_mem_free(m2);
	}
	/* a value this version does not know is refused */
	p.pte_kind = NVRM_PTE_KIND_SWIZZLED + 1;
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m2), NVRM_E_INVAL);
	p.pte_kind = 0;
	p.compress = NVRM_COMPRESS_ANY + 1;
	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m2), NVRM_E_INVAL);
}

/*
 * The information structure grew after NVRM_1.3: a caller built against
 * NVRM_1.3 passes the old size and gets only that much back, and nothing
 * is written past it.
 */
static void
test_mem_info_size(nvrm_client *cl, nvrm_mem *m)
{
	struct {
		nvrm_mem_info	info;
		uint8_t		guard[64];
	} buf;
	nvrm_mem_info mi = { sizeof(mi) };
	size_t v13 = offsetof(nvrm_mem_info, handle);
	size_t i;

	/* the old size is accepted, and only the old prefix is written */
	memset(&buf, 0xa5, sizeof(buf));
	buf.info.size = (uint32_t)v13;
	CHECK_EQ(nvrm_mem_info_get(m, &buf.info), NVRM_OK);
	CHECK_EQ(buf.info.size, v13);
	CHECK(buf.info.bytes != 0);
	for (i = 0; i < sizeof(buf.guard); i++)
		if (buf.guard[i] != 0xa5)
			break;
	CHECK_EQ(i, sizeof(buf.guard));
	/* the whole size; and size 0, which is the old structure: nothing is
	 * written past it, so a NVRM_2.0 caller that leaves size 0 is safe */
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_OK);
	CHECK_EQ(mi.size, sizeof(mi));
	memset(&buf, 0xa5, sizeof(buf));
	buf.info.size = 0;
	CHECK_EQ(nvrm_mem_info_get(m, &buf.info), NVRM_OK);
	CHECK_EQ(buf.info.size, v13);
	CHECK(buf.info.bytes != 0);
	for (i = 0; i < sizeof(buf.guard); i++)
		if (buf.guard[i] != 0xa5)
			break;
	CHECK_EQ(i, sizeof(buf.guard));
	CHECK_EQ(buf.info.handle, 0xa5a5a5a5a5a5a5a5ULL);
	/* a size that is neither is refused */
	mi.size = 3;
	CHECK_EQ(nvrm_mem_info_get(m, &mi), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "nvrm_mem_info.size") != NULL);
}

/*
 * An access goes through a mapping that allows it: an object with a
 * read-only mapping and a read/write one can be written to.
 */
static void
test_cpu_rw_mapping(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	uint32_t v = 0x1234, back = 0;
	void *ro, *rw;

	setup("discrete", "amd64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 8, 1);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	/* the read-only mapping is the first one */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &ro), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &rw),
	    NVRM_OK);
	CHECK_EQ(nvrm_mem_write(m, 0, &v, sizeof(v)), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(m, 0, &back, sizeof(back)), NVRM_OK);
	CHECK_EQ(back, v);
	nvrm_mem_free(m);

	/* a mapping that allows nothing is no mapping at all */
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &ro), NVRM_OK);
	CHECK_EQ(nvrm_mem_write(m, 0, &v, sizeof(v)), NVRM_E_DENIED);
	CHECK(strstr(nvrm_client_errmsg(cl), "no mapping") != NULL);
	CHECK_EQ(nvrm_mem_read(m, 0, &back, sizeof(back)), NVRM_OK);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
}

/*
 * The client's lock covers the adoption of a new object: two threads that
 * allocate at the same time both get their object into the client's list,
 * and the counters count each of them once.
 */
struct alloc_arg {
	nvrm_client	*cl;
	nvrm_mem	*m;
	int		rc;
};

static pthread_mutex_t adopt_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned adopt_inside;
static unsigned adopt_max;

/*
 * The test seam at the start of the adoption.  The thread stays here a
 * little while, so that the other threads reach the same place: the
 * client's lock must keep them out, one at a time.  A second thread inside
 * the seam at the same time means the lock does not cover the adoption.
 */
static void
adopt_hook(void)
{
	struct timespec ts = { 0, 50000000 };	/* 50 ms */

	pthread_mutex_lock(&adopt_lock);
	adopt_inside++;
	if (adopt_inside > adopt_max)
		adopt_max = adopt_inside;
	pthread_mutex_unlock(&adopt_lock);
	(void)nanosleep(&ts, NULL);
	pthread_mutex_lock(&adopt_lock);
	adopt_inside--;
	pthread_mutex_unlock(&adopt_lock);
}

static void *
alloc_thread(void *arg)
{
	struct alloc_arg *a = arg;
	nvrm_mem_params p = { sizeof(p) };

	p.kind = NVRM_MEM_SYSMEM;
	p.bytes = 4096;
	a->rc = nvrm_mem_alloc(a->cl, &p, &a->m);
	return (NULL);
}

/* The objects the client holds: the list the core keeps. */
static unsigned
client_mems(nvrm_client *cl)
{
	const nvrm_mem *m;
	unsigned n = 0;

	for (m = cl->mems; m != NULL; m = m->next)
		n++;
	return (n);
}

static void
test_concurrent_alloc(nvrm_client *cl)
{
	nvrm_client_stats st = { sizeof(st) };
	struct alloc_arg args[4];
	pthread_t th[4];
	unsigned i, base, base_mem;

	stats_get(cl, &st);
	base_mem = st.live_mem;
	base = client_mems(cl);
	adopt_inside = 0;
	adopt_max = 0;
	nvrm_mem_adopt_hook = adopt_hook;
	for (i = 0; i < 4; i++) {
		args[i].cl = cl;
		args[i].m = NULL;
		args[i].rc = -1;
		CHECK_EQ(pthread_create(&th[i], NULL, alloc_thread, &args[i]),
		    0);
	}
	for (i = 0; i < 4; i++)
		CHECK_EQ(pthread_join(th[i], NULL), 0);
	nvrm_mem_adopt_hook = NULL;
	/* the client's lock kept the threads apart: one at a time in the
	 * adoption, and every object in the list */
	CHECK_EQ(adopt_max, 1);
	for (i = 0; i < 4; i++)
		CHECK_EQ(args[i].rc, NVRM_OK);
	/* every object is in the client's list, and counted once */
	CHECK_EQ(client_mems(cl), base + 4);
	stats_get(cl, &st);
	CHECK_EQ(st.live_mem, base_mem + 4);
	for (i = 0; i < 4; i++)
		nvrm_mem_free(args[i].m);
	CHECK_EQ(client_mems(cl), base);
	stats_get(cl, &st);
	CHECK_EQ(st.live_mem, base_mem);
}

/*
 * The message of a call is written and read under the client's error lock:
 * a thread that reads it never sees half a message, and the calls of the
 * threads do not disturb one another.
 */
struct msg_arg {
	nvrm_mem	*m;
	int		which;
	int		rc;
	char		msg[160];
};

static void *
msg_thread(void *arg)
{
	struct msg_arg *a = arg;
	nvrm_cpu_map_params mp = { sizeof(mp) };
	void *addr;

	mp.prot = NVRM_CPU_READ;
	if (a->which == 0)
		mp.size = 1;		/* the size is wrong */
	else
		mp.fixed = 0x1001;	/* the address is not page aligned */
	a->rc = nvrm_mem_map_cpu_at(a->m, &mp, &addr);
	strlcpy(a->msg, nvrm_client_errmsg(a->m->cl), sizeof(a->msg));
	return (NULL);
}

static void
test_thread_messages(nvrm_client *cl, nvrm_mem *m)
{
	struct msg_arg args[4];
	pthread_t th[4];
	unsigned i;

	for (i = 0; i < 4; i++) {
		args[i].m = m;
		args[i].which = (int)(i % 2);
		args[i].rc = -1;
		args[i].msg[0] = '\0';
		CHECK_EQ(pthread_create(&th[i], NULL, msg_thread, &args[i]), 0);
	}
	for (i = 0; i < 4; i++)
		CHECK_EQ(pthread_join(th[i], NULL), 0);
	for (i = 0; i < 4; i++) {
		CHECK_EQ(args[i].rc, NVRM_E_INVAL);
		/* the message is one whole message, never half of one; it may
		 * be empty, because another thread's call clears it */
		if (strcmp(args[i].msg, "") == 0)
			continue;
		CHECK(strstr(args[i].msg, "nvrm_cpu_map_params.size") != NULL ||
		    strstr(args[i].msg,
		    "not a multiple of the host page size") != NULL);
	}
}
