/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * mem_test_va_cases.h - 7 test cases: va_basic, va_take, va_fixed_and_free, ... of mem_test.  Included by mem_test.c, in order; not a file of its own.
 */

/* The two host platforms the attribute rule is checked on (platform/<arch>/). */
#define HOST_ARM64	nvrm_platform_by_name("arm64")
#define HOST_AMD64	nvrm_platform_by_name("amd64")

#define KiB	1024ULL
#define MiB	(1024ULL * KiB)

static void
fail_calloc_at(int n)
{
	calloc_calls = 0;
	calloc_fail_at = n;
}

static int
stats_get(nvrm_client *cl, nvrm_client_stats *st)
{
	return (nvrm_client_stats_get(cl, st));
}

static nvrm_fake_mem_test_stats
tstats(void)
{
	nvrm_fake_mem_test_stats st;

	nvrm_fake_mem_test_stats_get(&st);
	return (st);
}

static nvrm_fake_mem_stats
bstats(void)
{
	return (tstats().base);
}

/* Leaks the last-close sweep has found, since the process began. */
static unsigned
leaked(void)
{
	return (tstats().leaked_objects);
}

/* The count at the start of the running test: a test that plants a leak
 * must not fail the clean checks of the tests after it. */
static unsigned leaked_base;

/* ---- the VA allocator ---------------------------------------------------- */

static void
test_va_basic(void)
{
	nvrm_va *va;
	uint64_t a, b, c;

	CHECK(nvrm_va_new(10, 10) == NULL);
	CHECK(nvrm_va_new(11, 10) == NULL);
	va = nvrm_va_new(0x1000, 0x100000);
	CHECK(va != NULL);
	CHECK_EQ(nvrm_va_extents(va), 1);
	CHECK_EQ(nvrm_va_free_bytes(va), 0x100000 - 0x1000);
	/* first fit, lowest first */
	CHECK_EQ(nvrm_va_alloc(va, 0x2000, 0x1000, 0, 0, &a), NVRM_OK);
	CHECK_EQ(a, 0x1000);
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0, 0, 0, &b), NVRM_OK);
	CHECK_EQ(b, 0x3000);
	/* alignment: the next 64 KiB boundary */
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x10000, 0, 0, &c), NVRM_OK);
	CHECK_EQ(c, 0x10000);
	CHECK_EQ(nvrm_va_extents(va), 2);	/* a hole 0x4000..0x10000 */
	/* the hole is used before the top */
	CHECK_EQ(nvrm_va_alloc(va, 0x6000, 0x1000, 0, 0, &a), NVRM_OK);
	CHECK_EQ(a, 0x4000);
	/* arguments */
	CHECK_EQ(nvrm_va_alloc(va, 0, 0x1000, 0, 0, &a), NVRM_E_INVAL);
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 3, 0, 0, &a), NVRM_E_INVAL);
	/* nothing big enough */
	CHECK_EQ(nvrm_va_alloc(va, 0x200000, 0x1000, 0, 0, &a), NVRM_E_RANGE);
	nvrm_va_destroy(va);
	nvrm_va_destroy(NULL);
}

/*
 * The allocator takes a range a backend placed for us: the address the RM
 * chose is not the address the core picked.  Every shape of the range is
 * covered: the whole of an extent, its head, its tail, a range inside it,
 * and the ranges that are not free.
 */
static void
test_va_take(void)
{
	nvrm_va *va;
	uint64_t a;

	/* nothing to take, and a range that wraps */
	va = nvrm_va_new(0x1000, 0x20000);
	CHECK_EQ(nvrm_va_take(va, 0x1000, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_va_take(va, UINT64_MAX - 1, 4), NVRM_E_INVAL);
	/* a range outside the space */
	CHECK_EQ(nvrm_va_take(va, 0x30000, 0x1000), NVRM_E_RANGE);
	/* a range with a hole in it: the middle is used */
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x4000, &a), NVRM_OK);
	CHECK_EQ(nvrm_va_take(va, 0x2000, 0x4000), NVRM_E_RANGE);
	nvrm_va_destroy(va);

	/* the whole of an extent: the extent goes */
	va = nvrm_va_new(0x1000, 0x20000);
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x2000, &a), NVRM_OK);
	CHECK_EQ(nvrm_va_take(va, 0x1000, 0x1000), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 1);
	CHECK_EQ(nvrm_va_free_bytes(va), 0x1f000 - 0x1000 - 0x1000);
	nvrm_va_destroy(va);

	/* the head of an extent: the part before the range stays free */
	va = nvrm_va_new(0x1000, 0x20000);
	CHECK_EQ(nvrm_va_take(va, 0x2800, 0x1d800), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 1);
	CHECK_EQ(nvrm_va_free_bytes(va), 0x1800);
	nvrm_va_destroy(va);

	/* the tail of an extent: the part after the range stays free */
	va = nvrm_va_new(0x1000, 0x20000);
	CHECK_EQ(nvrm_va_take(va, 0x1000, 0x1800), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 1);
	CHECK_EQ(nvrm_va_free_bytes(va), 0x1f000 - 0x1800);
	nvrm_va_destroy(va);

	/* a range inside one extent: the extent is split in two */
	va = nvrm_va_new(0x1000, 0x20000);
	CHECK_EQ(nvrm_va_take(va, 0x8000, 0x1000), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 2);
	CHECK_EQ(nvrm_va_free_bytes(va), 0x1f000 - 0x1000);
	/* the allocator cannot allocate the memory for the split */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_va_take(va, 0x1a000, 0x1000), NVRM_E_NOMEM);
	fail_calloc_at(0);
	nvrm_va_destroy(va);
}
static void
test_va_fixed_and_free(void)
{
	nvrm_va *va = nvrm_va_new(0x1000, 0x20000);
	uint64_t a;

	/* fixed in the middle splits the extent in two */
	CHECK_EQ(nvrm_va_alloc(va, 0x2000, 0x1000, 1, 0x8000, &a), NVRM_OK);
	CHECK_EQ(a, 0x8000);
	CHECK_EQ(nvrm_va_extents(va), 2);
	/* the same range again is not free */
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x9000, &a), NVRM_E_RANGE);
	/* overlapping its start */
	CHECK_EQ(nvrm_va_alloc(va, 0x2000, 0x1000, 1, 0x7000, &a), NVRM_E_RANGE);
	/* below the space */
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x0, &a), NVRM_E_RANGE);
	/* above the space */
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x30000, &a), NVRM_E_RANGE);
	/* a fixed address that breaks the alignment */
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x10000, 1, 0x11000, &a), NVRM_E_INVAL);
	/* head of an extent, tail of an extent, the whole of an extent */
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x1000, &a), NVRM_OK);
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x7000, &a), NVRM_OK);
	CHECK_EQ(nvrm_va_alloc(va, 0x5000, 0x1000, 1, 0x2000, &a), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 1);	/* only 0xa000..0x20000 is left */
	/* free arguments */
	CHECK_EQ(nvrm_va_free(va, 0x8000, 0), NVRM_E_INVAL);
	CHECK_EQ(nvrm_va_free(va, 0x0, 0x1000), NVRM_E_INVAL);
	CHECK_EQ(nvrm_va_free(va, 0x20000, 0x1000), NVRM_E_INVAL);
	CHECK_EQ(nvrm_va_free(va, 0x1f000, 0x2000), NVRM_E_INVAL);
	/* free of space that is free */
	CHECK_EQ(nvrm_va_free(va, 0xb000, 0x1000), NVRM_E_RANGE);
	CHECK_EQ(nvrm_va_free(va, 0x9000, 0x2000), NVRM_E_RANGE);
	/* a hole with nothing next to it: a new extent, then both neighbours */
	CHECK_EQ(nvrm_va_free(va, 0x8000, 0x2000), NVRM_OK);	/* touches the top extent at 0xa000 */
	CHECK_EQ(nvrm_va_extents(va), 1);
	CHECK_EQ(nvrm_va_free(va, 0x2000, 0x1000), NVRM_OK);	/* alone */
	CHECK_EQ(nvrm_va_extents(va), 2);
	CHECK_EQ(nvrm_va_free(va, 0x4000, 0x1000), NVRM_OK);	/* alone, after it */
	CHECK_EQ(nvrm_va_extents(va), 3);
	CHECK_EQ(nvrm_va_free(va, 0x3000, 0x1000), NVRM_OK);	/* joins both */
	CHECK_EQ(nvrm_va_extents(va), 2);
	CHECK_EQ(nvrm_va_free(va, 0x1000, 0x1000), NVRM_OK);	/* extends the first at its start */
	CHECK_EQ(nvrm_va_free(va, 0x5000, 0x3000), NVRM_OK);	/* the rest of the hole */
	CHECK_EQ(nvrm_va_extents(va), 1);
	CHECK_EQ(nvrm_va_free_bytes(va), 0x20000 - 0x1000);
	nvrm_va_destroy(va);
}

static void
test_va_edges(void)
{
	nvrm_va *va;
	uint64_t a;

	/* an alignment that wraps past the top of the 64-bit range skips the
	 * extent instead of wrapping to a low address */
	va = nvrm_va_new(0x8000000000000001ULL, 0xfffffffffffff000ULL);
	CHECK(va != NULL);
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 1ULL << 63, 0, 0, &a), NVRM_E_RANGE);
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 0, 0, &a), NVRM_OK);
	CHECK_EQ(a, 0x8000000000001000ULL);
	nvrm_va_destroy(va);
	/* an aligned start that lands at or beyond the end of its extent */
	va = nvrm_va_new(0x1100, 0x1800);
	CHECK_EQ(nvrm_va_alloc(va, 0x100, 0x1000, 0, 0, &a), NVRM_E_RANGE);
	nvrm_va_destroy(va);
}

static void
test_va_oom(void)
{
	nvrm_va *va;
	uint64_t a;

	fail_calloc_at(1);
	CHECK(nvrm_va_new(0, 0x10000) == NULL);
	fail_calloc_at(2);
	CHECK(nvrm_va_new(0, 0x10000) == NULL);
	fail_calloc_at(0);
	va = nvrm_va_new(0, 0x10000);
	/* the split needs a node: it fails and the allocator is unchanged */
	fail_calloc_at(1);
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x4000, &a), NVRM_E_NOMEM);
	fail_calloc_at(0);
	CHECK_EQ(nvrm_va_extents(va), 1);
	CHECK_EQ(nvrm_va_free_bytes(va), 0x10000);
	CHECK_EQ(nvrm_va_alloc(va, 0x1000, 0x1000, 1, 0x4000, &a), NVRM_OK);
	/* a free of space with used neighbours needs a node */
	CHECK_EQ(nvrm_va_alloc(va, 0x3000, 0x1000, 1, 0x8000, &a), NVRM_OK);
	fail_calloc_at(1);
	CHECK_EQ(nvrm_va_free(va, 0x9000, 0x1000), NVRM_E_NOMEM);
	fail_calloc_at(0);
	CHECK_EQ(nvrm_va_extents(va), 3);
	CHECK_EQ(nvrm_va_free(va, 0x9000, 0x1000), NVRM_OK);
	CHECK_EQ(nvrm_va_extents(va), 4);
	nvrm_va_destroy(va);
}

/* A shadow bitmap against 20000 random operations: after every one, the
 * allocator's free bytes and extent count are those of the shadow. */
#define SHADOW_PAGES	512

static void
test_va_shadow(void)
{
	static unsigned char used[SHADOW_PAGES];
	static uint64_t start[SHADOW_PAGES], len[SHADOW_PAGES];
	nvrm_va *va = nvrm_va_new(0, SHADOW_PAGES * 4096ULL);
	unsigned live = 0, i, j, free_pages, extents, op;
	uint64_t a, n, al;
	int rc, bad = 0;

	srandom(7);
	for (i = 0; i < 20000 && !bad; i++) {
		op = random() % 3;
		if (op != 0 && live > 0) {
			j = random() % live;
			rc = nvrm_va_free(va, start[j], len[j]);
			bad |= rc != NVRM_OK;
			memset(used + start[j] / 4096, 0, len[j] / 4096);
			start[j] = start[live - 1];
			len[j] = len[live - 1];
			live--;
		} else if (live < SHADOW_PAGES) {
			n = (1 + random() % 8) * 4096ULL;
			al = 4096ULL << (random() % 4);
			rc = nvrm_va_alloc(va, n, al, 0, 0, &a);
			if (rc == NVRM_OK) {
				for (j = 0; j < n / 4096; j++)
					bad |= used[a / 4096 + j] != 0;
				memset(used + a / 4096, 1, n / 4096);
				start[live] = a;
				len[live++] = n;
				bad |= (a & (al - 1)) != 0;
			} else
				bad |= rc != NVRM_E_RANGE;
		}
		free_pages = extents = 0;
		for (j = 0; j < SHADOW_PAGES; j++) {
			free_pages += !used[j];
			extents += !used[j] && (j == 0 || used[j - 1]);
		}
		bad |= nvrm_va_free_bytes(va) != free_pages * 4096ULL;
		bad |= nvrm_va_extents(va) != extents;
	}
	CHECK(bad == 0);
	nvrm_va_destroy(va);
}

/* ---- the memory attribute rule ----------------------------------------- */

static void
test_attr_rule(void)
{
	nvrm_u64 unk = { 0, NVRM_R_OS_NOT_REPORTED, NVRM_S_OS };
	nvrm_u64 on = { 1, NVRM_R_NONE, NVRM_S_OS };
	nvrm_u64 off = { 0, NVRM_R_NONE, NVRM_S_OS };

	const int C = NVRM_COH_CACHED;

	/* cached system memory is write-back everywhere, whatever the flag says */
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_SYSMEM, C, HOST_ARM64, &on), NVRM_ATTR_CACHED);
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_SYSMEM, C, HOST_ARM64, &unk), NVRM_ATTR_CACHED);
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_SYSMEM, C, HOST_AMD64, &off), NVRM_ATTR_CACHED);
	/* system memory its owner made write-combined, or uncached (an import):
	 * write-combining, and the Device rule on every host */
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_SYSMEM, NVRM_COH_WC, HOST_ARM64, &off), NVRM_ATTR_WC);
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_SYSMEM, NVRM_COH_WC, HOST_AMD64, &off), NVRM_ATTR_WC);
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_SYSMEM, NVRM_COH_UNCACHED, HOST_ARM64, &off), NVRM_ATTR_DEVICE);
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_SYSMEM, NVRM_COH_UNCACHED, HOST_AMD64, &off), NVRM_ATTR_DEVICE);
	/* video memory off arm64: write-combined, whatever the flag says */
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_VIDMEM, C, HOST_AMD64, &on), NVRM_ATTR_WC);
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_VIDMEM, C, HOST_AMD64, &unk), NVRM_ATTR_WC);
	/* arm64: Device where the OS layer falls back, or does not say */
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_VIDMEM, C, HOST_ARM64, &on), NVRM_ATTR_DEVICE);
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_VIDMEM, C, HOST_ARM64, &unk), NVRM_ATTR_DEVICE);
	/* arm64 where write-combining is Normal non-cacheable */
	CHECK_EQ(nvrm_cpu_attr_rule(NVRM_PLACE_VIDMEM, C, HOST_ARM64, &off), NVRM_ATTR_WC);
}

/* ---- helpers for the memory core --------------------------------------- */

static nvrm_ctx *ctx;

static void
setup(const char *profile, const char *host)
{
	char err[200];

	leaked_base = leaked();
	nvrm_fake_inject_va_granule(0);	/* the granule of the profile, unless the test sets one */
	setenv("NVRM_FAKE_PROFILE", profile, 1);
	if (host != NULL)
		setenv("NVRM_FAKE_HOST", host, 1);
	else
		unsetenv("NVRM_FAKE_HOST");
	nvrm_enum_opts o = { "fake" };
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
}

static void
teardown(void)
{
	nvrm_close(ctx);
	ctx = NULL;
	nvrm_fake_mem_fail_clear();
}

static nvrm_client *
open_client(unsigned flags, unsigned map_slots, unsigned export_slots)
{
	nvrm_open_opts o = { 0, flags, map_slots, export_slots };
	nvrm_client *cl = NULL;
	char err[200];

	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &o, &cl, err,
	    sizeof(err)), NVRM_OK);
	return (cl);
}

static nvrm_mem *
alloc_mem(nvrm_client *cl, int kind, uint64_t bytes, uint64_t page_size)
{
	nvrm_mem_params p = { 0, (uint32_t)kind, 0, 0, bytes, 0, page_size, 0, 0 };
	nvrm_mem *m = NULL;

	CHECK_EQ(nvrm_mem_alloc(cl, &p, &m), NVRM_OK);
	return (m);
}

static uint64_t
reserve(nvrm_client *cl, uint64_t bytes, uint32_t flags, uint64_t fixed)
{
	nvrm_va_params p = { .flags = flags, .bytes = bytes, .fixed = fixed };
	uint64_t va = 0;

	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	return (va);
}
