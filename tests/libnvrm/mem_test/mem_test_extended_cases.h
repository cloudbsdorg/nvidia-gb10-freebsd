/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_extended_cases.h - 5 test cases: extended_maps, mmap_fixed_rc, mmap_excl_errno, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

static void
test_extended_maps(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	void *fixed;

	setup("discrete", "amd64");
	cl = open_client(NVRM_OPEN_ALLOW_MAP, 8, 1);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 8192, 0);

	fixed = test_map_cpu_at_params(cl, m);
	test_fixed_busy(cl);
	test_fixed_atomic(cl);
	test_overmap_cpu(cl, m, fixed);
	test_overmap_cpu_fail(cl, m);
	test_overmap_cpu_replaced(cl, m);
	test_unmap_gpu_range(cl);
	test_unmap_gpu_range_partial(cl);
	test_map_list(m);
	test_map_cpu_refused(cl, m);
	test_alloc_page_kind(cl);
	test_mem_info_size(cl, m);
	test_concurrent_alloc(cl);
	test_thread_messages(cl, m);

	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
	test_cpu_rw_mapping();
}

/* Use a whole device allocation page for exact pool deltas. */
#define MEMORY_INFO_TEST_BYTES (64 * KiB)

static void
check_live_pool(const char *profile, bool shared)
{
	nvrm_client *first, *second;
	nvrm_device *device;
	nvrm_mem *device_memory, *host_memory;
	uint64_t free_bytes = 0, total = 0, capacity;

	setup(profile, NULL);
	device = nvrm_device_get(ctx, 0);
	CHECK_EQ(nvrm_device_memory_info(device, &free_bytes, &total), NVRM_OK);
	CHECK_EQ(free_bytes, total);
	CHECK(total >= MEMORY_INFO_TEST_BYTES);
	capacity = total;

	first = open_client(0, 0, 0);
	second = open_client(0, 0, 0);
	device_memory = alloc_mem(first, NVRM_MEM_VRAM, MEMORY_INFO_TEST_BYTES, 0);
	host_memory = alloc_mem(second, NVRM_MEM_SYSMEM, MEMORY_INFO_TEST_BYTES, 0);
	CHECK_EQ(nvrm_device_memory_info(device, &free_bytes, &total), NVRM_OK);
	CHECK_EQ(total, capacity);
	CHECK_EQ(free_bytes + MEMORY_INFO_TEST_BYTES +
	    (shared ? MEMORY_INFO_TEST_BYTES : 0), capacity);

	nvrm_mem_free(device_memory);
	CHECK_EQ(nvrm_device_memory_info(device, &free_bytes, &total), NVRM_OK);
	CHECK_EQ(free_bytes + (shared ? MEMORY_INFO_TEST_BYTES : 0), capacity);
	nvrm_mem_free(host_memory);
	nvrm_client_close(first);
	nvrm_client_close(second);
	CHECK_EQ(nvrm_device_memory_info(device, &free_bytes, &total), NVRM_OK);
	CHECK_EQ(free_bytes, capacity);
	teardown();
}

static void
test_memory_info(void)
{
	check_live_pool("discrete", false);
	check_live_pool("unified", true);
}

#define MEM_TESTS(X, N)						\
	X("gap", test_fake_refuses_busy_release) \
	X("gap", test_reserve_below) \
	X("gap", test_fork_handler_renews_locks) \
	X("gap", test_fake_high_placement) \
	X("large", test_large_unified) \
	X("large", test_large_discrete) \
	X("va", test_va_basic) \
	X("va", test_va_take) \
	X("va", test_va_fixed_and_free) \
	X("va", test_va_edges) \
	X("va", test_va_oom) \
	X("va", test_va_shadow) \
	X("va", test_va_placed) \
	X("alloc", test_alloc_v13_params) \
	X("alloc", test_alloc_size_zero_is_old_structure) \
	X("errmsg", test_errmsg_per_client) \
	X("errmsg", test_errmsg_threads) \
	X("attr", test_attr_rule) \
	X("client", test_client_open) \
	X("client", test_client_independent) \
	X("reserve", test_reserve) \
	X("alloc", test_alloc) \
	X("alloc", test_register_user) \
	X("gpu", test_map_gpu) \
	X("gpu", test_gpu_model) \
	X("sparse", test_sparse) \
	X("cpu", test_cpu_map) \
	X("cpu", test_extended_maps) \
	X("cpu", test_device_attr) \
	X("readback", test_readback) \
	X("loop", test_loop) \
	X("share", test_share) \
	X("share", test_fake_device) \
	X("va", test_va_gaps) \
	X("gaps", test_gaps) \
	X("release", test_release_failures) \
	X("alloc", test_default_page) \
	X("share", test_import_unexported) \
	X("client", test_spare_rights) \
	X("close-sweep", test_close_frees_mem) \
	X("fork", test_fork_child) \
	X("fork", test_fork_user_pages) \
	X("fork", test_orphan_count) \
	X("share", test_same_client_import) \
	X("share", test_user_pages_twice) \
	X("fork", test_fork_generation) \
	X("stats", test_stats_v11_size) \
	X("channel", test_close_with_channel) \
	X("mmap", test_mmap_fixed_rc) \
	X("mmap", test_mmap_excl_errno) \
	X("info", test_info_no_stack) \
	X("memory-info", test_memory_info) \
	X("limits", test_client_limits)

/* nvrm_mmap_range_taken(): a fixed range that was refused with ENOMEM or
 * EEXIST is taken (or out of address space); everything else is another
 * failure, and so is any refusal of a mapping with no fixed address. */
static void
test_mmap_fixed_rc(void)
{
	CHECK(nvrm_mmap_range_taken(0x10000, ENOMEM));
	CHECK(nvrm_mmap_range_taken(0x10000, EEXIST));
	CHECK(!nvrm_mmap_range_taken(0x10000, EINVAL));
	CHECK(!nvrm_mmap_range_taken(0x10000, EACCES));
	CHECK(!nvrm_mmap_range_taken(0, ENOMEM));
	CHECK(!nvrm_mmap_range_taken(0, EEXIST));
}

/* The real kernel gives the answer the helper names: a fixed, exclusive map
 * over a taken range fails with an errno the helper calls taken. */
static void
test_mmap_excl_errno(void)
{
	void *a = mmap(NULL, 8192, PROT_READ, MAP_ANON | MAP_PRIVATE, -1, 0);
	void *b;

	CHECK(a != MAP_FAILED);
	b = mmap(a, 4096, PROT_READ, MAP_ANON | MAP_PRIVATE | MAP_FIXED |
	    MAP_EXCL, -1, 0);
	CHECK(b == MAP_FAILED);
	CHECK(nvrm_mmap_range_taken((uint64_t)(uintptr_t)a, errno));
	munmap(a, 8192);
}

static void __attribute__((noinline))
poison_stack(void)
{
	volatile unsigned char junk[2048];
	size_t i;

	for (i = 0; i < sizeof(junk); i++)
		junk[i] = 0xa5;
}

/* The structure nvrm_mem_info_get() returns has no stack in it: the bytes
 * after the last member (the tail padding) are zero.  The stack under the
 * call is filled with a pattern first, so that a copy of an unset local shows. */
/* A device that reports a limit beyond 32 bits is kept at the largest 32-bit
 * value, never wrapped to a small one; one that does not report is 0. */
static void
test_client_limits(void)
{
	nvrm_client *cl;

	nvrm_fake_inject_value(NVRM_P_MAX_WARPS_PER_MP, 1ULL << 32);
	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	CHECK_EQ(cl->max_warps_per_mp, UINT32_MAX);
	nvrm_client_close(cl);
	teardown();
	nvrm_fake_inject_value(NVRM_P_MAX_WARPS_PER_MP, 40);
	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	CHECK_EQ(cl->max_warps_per_mp, 40);
	nvrm_client_close(cl);
	teardown();
	nvrm_fake_inject_clear();
}

static void
test_info_no_stack(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	union {
		nvrm_mem_info	i;
		unsigned char	b[sizeof(nvrm_mem_info)];
	} u;
	size_t end = offsetof(nvrm_mem_info, compress_policy) +
	    sizeof(u.i.compress_policy), k;

	/* compress_policy is the last member: only padding is after it */
	_Static_assert(offsetof(nvrm_mem_info, compress_policy) +
	    sizeof(uint32_t) + 8 > sizeof(nvrm_mem_info),
	    "a member was added after compress_policy: end is not the end");

	setup("discrete", "amd64");
	cl = open_client(0, 0, 0);
	m = alloc_mem(cl, NVRM_MEM_SYSMEM, 4096, 0);
	memset(&u, 0xcc, sizeof(u));
	u.i.size = sizeof(u.i);
	poison_stack();
	CHECK_EQ(nvrm_mem_info_get(m, &u.i), NVRM_OK);
	CHECK(end <= sizeof(u));
	for (k = end; k < sizeof(u); k++)
		CHECK_EQ(u.b[k], 0);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	teardown();
}

T_TABLE(tests, MEM_TESTS);

int
main(void)
{
	unsetenv("NVRM_BACKEND");
	setenv("NVRM_BACKEND", "fake", 1);
	t_run(tests, sizeof(tests) / sizeof(tests[0]));
	return (t_done("mem_test"));
}
