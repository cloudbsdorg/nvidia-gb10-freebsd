/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * va_limit_test.c - the address limits of the classes, the limit of a VA
 * reservation and the low window of a client (NVRM_2.5).
 *
 * The widths are written here from the class headers of open-gpu-kernel-modules
 * (clc36f.h to clca6f.h for the host classes, clc7c0.h for the compute
 * classes, clc7b5.h and clc8b5.h for the copy classes), not read from the
 * table of the library.
 */
#include <sys/mman.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_compute.h>
#include <nvrm/nvrm_sem.h>

#include "nvrm_internal.h"
#include "nvrm_fake.h"
#include "t.h"
#include "fault_calloc.h"

#define TWO_TO(bits)	(1ULL << (bits))

enum { ERR_MAX = 200, MAX_CHANNELS = 256, FILL_MAX = 64, MIB = 1 << 20,
    SEM_POOLS = 4 };

static nvrm_ctx *ctx;

static nvrm_client *
open_profile(const char *profile)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_open_opts oo = { .flags = NVRM_OPEN_ALLOW_MAP };
	nvrm_client *cl = NULL;
	char err[ERR_MAX];

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", profile, 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &oo, &cl, err,
	    sizeof(err)), NVRM_OK);
	return (cl);
}

static void
close_profile(nvrm_client *cl)
{
	nvrm_client_close(cl);
	nvrm_close(ctx);
	ctx = NULL;
}

/* The widths of the fields, by class and use. */
static void
test_class_limits(void)
{
	static const struct {
		uint32_t cls;
		enum nvrm_va_use use;
		int bits;		/* 0: no row */
	} rows[] = {
		{ 0xc36f, NVRM_VA_USE_PUSHBUFFER, 40 },
		{ 0xc56f, NVRM_VA_USE_PUSHBUFFER, 40 },
		{ 0xc86f, NVRM_VA_USE_PUSHBUFFER, 40 },
		{ 0xca6f, NVRM_VA_USE_PUSHBUFFER, 40 },
		{ 0xc36f, NVRM_VA_USE_HOST_SEMAPHORE, 40 },
		{ 0xc46f, NVRM_VA_USE_HOST_SEMAPHORE, 40 },
		{ 0xc56f, NVRM_VA_USE_HOST_SEMAPHORE, 40 },
		{ 0xc86f, NVRM_VA_USE_HOST_SEMAPHORE, 57 },
		{ 0xc96f, NVRM_VA_USE_HOST_SEMAPHORE, 57 },
		{ 0xca6f, NVRM_VA_USE_HOST_SEMAPHORE, 57 },
		{ 0xc3c0, NVRM_VA_USE_REPORT_SEMAPHORE, 40 },
		{ 0xc7c0, NVRM_VA_USE_REPORT_SEMAPHORE, 40 },
		{ 0xcec0, NVRM_VA_USE_REPORT_SEMAPHORE, 40 },
		{ 0xc5c0, NVRM_VA_USE_QMD, 40 },
		{ 0xc7c0, NVRM_VA_USE_QMD, 40 },
		{ 0xcbc0, NVRM_VA_USE_QMD, 40 },
		{ 0xc7c0, NVRM_VA_USE_PROGRAM, 49 },
		{ 0xcec0, NVRM_VA_USE_PROGRAM, 49 },
		{ 0xc5b5, NVRM_VA_USE_COPY, 49 },
		{ 0xc7b5, NVRM_VA_USE_COPY, 49 },
		{ 0xc8b5, NVRM_VA_USE_COPY, 57 },
		{ 0xcab5, NVRM_VA_USE_COPY, 57 },
		/* a class of another engine for the use, or no class */
		{ 0xc7b5, NVRM_VA_USE_HOST_SEMAPHORE, 0 },
		{ 0xc56f, NVRM_VA_USE_QMD, 0 },
		{ 0xc7c0, NVRM_VA_USE_COPY, 0 },
		{ 0x1234, NVRM_VA_USE_PUSHBUFFER, 0 },
		{ 0, NVRM_VA_USE_PUSHBUFFER, 0 },
		{ 0xc56f, 0, 0 },
		{ 0xc56f, 99, 0 },
	};
	uint64_t limit;
	unsigned i;

	for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
		limit = 0xdead;
		if (rows[i].bits == 0) {
			CHECK_EQ(nvrm_class_va_limit(rows[i].cls, rows[i].use,
			    &limit), NVRM_E_NOTSUP);
			continue;
		}
		CHECK_EQ(nvrm_class_va_limit(rows[i].cls, rows[i].use, &limit),
		    NVRM_OK);
		CHECK_EQ(limit, TWO_TO(rows[i].bits));
	}
	CHECK_EQ(nvrm_class_va_limit(0xc56f, NVRM_VA_USE_PUSHBUFFER, NULL),
	    NVRM_E_INVAL);
}

/* The limits of the device of a client come from its own classes. */
static void
test_client_limits(void)
{
	static const struct {
		const char *profile;
		int host_semaphore_bits;	/* the others are 40, 40, 49 */
		int copy_bits;
	} devices[] = {
		{ "discrete", 57, 57 },
		{ "unified", 57, 57 },
		{ "gb100", 57, 57 },
	};
	nvrm_client *cl;
	uint64_t limit;
	unsigned i;

	for (i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
		cl = open_profile(devices[i].profile);
		CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_PUSHBUFFER, &limit),
		    NVRM_OK);
		CHECK_EQ(limit, TWO_TO(40));
		CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_HOST_SEMAPHORE,
		    &limit), NVRM_OK);
		CHECK_EQ(limit, TWO_TO(devices[i].host_semaphore_bits));
		CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_REPORT_SEMAPHORE,
		    &limit), NVRM_OK);
		CHECK_EQ(limit, TWO_TO(40));
		CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_QMD, &limit),
		    NVRM_OK);
		CHECK_EQ(limit, TWO_TO(40));
		CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_PROGRAM, &limit),
		    NVRM_OK);
		CHECK_EQ(limit, TWO_TO(49));
		CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_COPY, &limit),
		    NVRM_OK);
		CHECK_EQ(limit, TWO_TO(devices[i].copy_bits));
		close_profile(cl);
	}
	/* a device that names no class: the narrowest field known */
	cl = open_profile("sparse");
	CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_COPY, &limit), NVRM_OK);
	CHECK_EQ(limit, TWO_TO(40));
	CHECK_EQ(nvrm_client_va_limit(cl, NVRM_VA_USE_COPY, NULL), NVRM_E_INVAL);
	close_profile(cl);
}

/*
 * The limit of nvrm_va_params: read when size says it is there, ignored for a
 * caller built against NVRM_2.4.  The old structure is placed at the end of a
 * page with an unreadable page after it: a library that read the limit of it
 * would fault.
 */
static void
test_params_compat(void)
{
	nvrm_client *cl = open_profile("discrete");
	long page = sysconf(_SC_PAGESIZE);
	char *map = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0);
	nvrm_va_params *old;
	nvrm_va_params v = { .size = sizeof(v), .bytes = MIB };
	uint64_t va;

	CHECK(map != MAP_FAILED);
	CHECK_EQ(mprotect(map + page, page, PROT_NONE), 0);
	old = (nvrm_va_params *)(void *)(map + page - NVRM_VA_PARAMS_SIZE_2_4);
	memset(old, 0, NVRM_VA_PARAMS_SIZE_2_4);
	old->size = NVRM_VA_PARAMS_SIZE_2_4;
	old->bytes = MIB;
	CHECK_EQ(nvrm_va_reserve(cl, old, &va), NVRM_OK);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	old->size = 0;
	CHECK_EQ(nvrm_va_reserve(cl, old, &va), NVRM_OK);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	/* the new structure with a limit */
	v.limit = TWO_TO(40);
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	CHECK(va + MIB <= TWO_TO(40));
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	/* a limit that holds nothing of the size */
	v.limit = MIB;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "below") != NULL);
	/* another size is refused */
	v.size = NVRM_VA_PARAMS_SIZE_2_4 + 4;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_INVAL);
	munmap(map, 2 * page);
	close_profile(cl);
}

/*
 * A pool of semaphores on a device whose host semaphore field holds 40 bits
 * is below 2^40 even when the RM places high in a 57-bit space: the address
 * is not cut.
 */
static void
test_sem_pool_below_the_field(void)
{
	static const char *const profiles[] = { "discrete", "unified", "gb100" };
	nvrm_sem_pool_params p = { .slots = 64 };
	nvrm_sem_pool *pool = NULL;
	nvrm_sem_slot *slot = NULL;
	nvrm_client *cl;
	uint64_t va;
	unsigned i;

	setenv("NVRM_FAKE_VA_PLACEMENT", "high", 1);
	for (i = 0; i < sizeof(profiles) / sizeof(profiles[0]); i++) {
		cl = open_profile(profiles[i]);
		CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_OK);
		CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
		CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_OK);
		CHECK(va < TWO_TO(40));
		nvrm_sem_pool_destroy(pool);
		close_profile(cl);
	}
	unsetenv("NVRM_FAKE_VA_PLACEMENT");
}

/*
 * The rest of the low range filled by general reservations (halving sizes
 * until nothing fits): a channel, a compute queue and a semaphore pool still
 * open, from the window the client kept.
 */
static void
fill_general(nvrm_client *cl, uint64_t *held, unsigned *nheld)
{
	nvrm_va_params v = { .size = sizeof(v), .flags = NVRM_VA_SPARSE };
	uint64_t size = TWO_TO(57);

	while (size >= 4096 && *nheld < FILL_MAX) {
		v.bytes = size;
		if (nvrm_va_reserve(cl, &v, &held[*nheld]) == NVRM_OK)
			(*nheld)++;
		else
			size >>= 1;
	}
}

static void
test_full_low_range(void)
{
	static const char *const profiles[] = { "unified", "gb100", "discrete" };
	uint64_t held[FILL_MAX], va;
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE };
	nvrm_sem_pool_params sp = { .slots = 64 };
	nvrm_va_params v = { .size = sizeof(v), .bytes = 4096 };
	nvrm_sem_pool *pool = NULL;
	nvrm_compute *cx = NULL;
	nvrm_chan *ch = NULL;
	nvrm_client *cl;
	unsigned i, k, nheld;

	for (i = 0; i < sizeof(profiles) / sizeof(profiles[0]); i++) {
		cl = open_profile(profiles[i]);
		nheld = 0;
		fill_general(cl, held, &nheld);
		CHECK(nheld > 0);
		/* nothing general is left, below 2^40 or above */
		CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RANGE);
		CHECK_EQ(nvrm_chan_create(cl, &cp, &ch), NVRM_OK);
		CHECK_EQ(nvrm_compute_open(cl, nvrm_device_get(ctx, 0), &cx),
		    NVRM_OK);
		CHECK_EQ(nvrm_sem_pool_create(cl, &sp, &pool), NVRM_OK);
		nvrm_sem_pool_destroy(pool);
		nvrm_compute_close(cx);
		nvrm_chan_destroy(ch);
		for (k = 0; k < nheld; k++)
			CHECK_EQ(nvrm_va_release(cl, held[k]), NVRM_OK);
		close_profile(cl);
	}
}

/* The window holds what it says (64 channels at the default ring), and the
 * channel that does not fit is refused with the reason, nothing left. */
static void
test_window_is_full(void)
{
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE };
	nvrm_client_stats st = { .size = sizeof(st) };
	nvrm_chan *ch[MAX_CHANNELS];
	nvrm_client *cl = open_profile("discrete");
	uint64_t held[FILL_MAX];
	unsigned n = 0, nheld = 0, k;

	fill_general(cl, held, &nheld);
	while (n < MAX_CHANNELS && nvrm_chan_create(cl, &cp, &ch[n]) == NVRM_OK)
		n++;
	CHECK(n >= 64);
	CHECK(n < MAX_CHANNELS);
	CHECK(strstr(nvrm_client_errmsg(cl), "below") != NULL);
	for (k = 0; k < n; k++)
		nvrm_chan_destroy(ch[k]);
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.live_channels, 0);
	CHECK_EQ(st.live_reservations, nheld);
	CHECK_EQ(st.failed_releases, 0);
	for (k = 0; k < nheld; k++)
		CHECK_EQ(nvrm_va_release(cl, held[k]), NVRM_OK);
	close_profile(cl);
}

/* A fixed address inside the window is refused: the window is the library's. */
static void
test_fixed_in_window(void)
{
	nvrm_client *cl = open_profile("discrete");
	nvrm_va_params v = { .size = sizeof(v), .bytes = 4096,
	    .fixed = TWO_TO(40) - 4096 };
	uint64_t va;

	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RANGE);
	v.fixed = TWO_TO(40);
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	CHECK_EQ(va, TWO_TO(40));
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	close_profile(cl);
}

/* A backend that placed a reservation where it must not be (the placement is
 * made by the function given, fixed requests included or not): the
 * reservation is refused and the release the backend refuses is counted. */
static void
refused_release_counted(uint64_t limit, uint64_t placed,
    void (*place)(uint64_t))
{
	nvrm_client_stats st = { .size = sizeof(st) };
	nvrm_va_params v = { .size = sizeof(v), .bytes = 4096,
	    .limit = limit };
	nvrm_client *cl = open_profile("discrete");
	uint64_t va;

	place(placed);
	nvrm_fake_mem_fail(NVRM_FAKE_OP_VA_RELEASE, 1);
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RANGE);
	nvrm_fake_mem_fail_clear();
	CHECK_EQ(nvrm_client_stats_get(cl, &st), NVRM_OK);
	CHECK_EQ(st.failed_releases, 1);
	nvrm_fake_mem_va_place(0);
	close_profile(cl);
}

/* Above its limit. */
static void
test_post_check_release_counted(void)
{
	refused_release_counted(TWO_TO(40), TWO_TO(41),
	    nvrm_fake_mem_va_place_fixed);
}

/* A space too small to spare the window: the client has none, a limited
 * reservation is served by the general allocator and the space counts whole. */
static void
test_space_too_small_for_the_window(void)
{
	nvrm_vaspace_info vi = { .size = sizeof(vi) };
	nvrm_va_params v = { .size = sizeof(v), .bytes = 4096,
	    .limit = TWO_TO(40) };
	nvrm_client *cl = open_profile("tinyva");
	uint64_t va, free_before;

	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_OK);
	free_before = vi.free_bytes;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_OK);
	CHECK_EQ(vi.free_bytes, free_before - v.bytes);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	close_profile(cl);
}

/* A fixed request keeps its address when the fake is told to place the others
 * somewhere else. */
static void
test_fixed_keeps_its_address(void)
{
	nvrm_va_params v = { .size = sizeof(v), .bytes = 4096,
	    .fixed = TWO_TO(40) };
	nvrm_client *cl = open_profile("discrete");
	uint64_t va;

	nvrm_fake_mem_va_place(TWO_TO(41));
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	CHECK_EQ(va, TWO_TO(40));
	nvrm_fake_mem_va_place(0);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	close_profile(cl);
}

/* Outside the space. */
static void
test_backend_outside_the_space(void)
{
	refused_release_counted(0, TWO_TO(58), nvrm_fake_mem_va_place);
}

/* A backend that does not keep the window address it was told to take: the
 * reservation is refused. */
static void
test_backend_leaves_the_window_address(void)
{
	nvrm_va_params v = { .size = sizeof(v), .bytes = 4096,
	    .limit = TWO_TO(40) };
	nvrm_client *cl = open_profile("discrete");
	uint64_t va;

	nvrm_fake_mem_va_place_fixed(TWO_TO(30));
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "not at the window address") != NULL);
	nvrm_fake_mem_va_place(0);
	close_profile(cl);
}

/* A limit above the window's end does not use the window, and a fixed request
 * with a limit does not either; a request no range can hold names the limit
 * without the window. */
static void
test_limits_beyond_the_window(void)
{
	nvrm_va_params v = { .size = sizeof(v), .bytes = 4096,
	    .limit = TWO_TO(41) };
	nvrm_client *cl = open_profile("discrete");
	uint64_t va, low_va;

	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	CHECK(va + v.bytes <= TWO_TO(41));
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	v.limit = TWO_TO(40);
	v.fixed = TWO_TO(30);
	CHECK_EQ(nvrm_va_reserve(cl, &v, &low_va), NVRM_OK);
	CHECK_EQ(low_va, TWO_TO(30));
	CHECK_EQ(nvrm_va_release(cl, low_va), NVRM_OK);
	v.fixed = 0;
	v.limit = TWO_TO(41);
	v.bytes = TWO_TO(58);
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RANGE);
	CHECK(strstr(nvrm_client_errmsg(cl), "low window") == NULL);
	close_profile(cl);
}

/*
 * What the RM asks of a fixed reservation (virtual_mem.c, gpu_vaspace.c,
 * eheap_old.c of open-gpu-kernel-modules): an address that is a multiple of
 * 128 KiB (the larger of the big page size and the compression page size), a
 * size raised to a multiple of 64 KiB, and all of that range free; the answer
 * to any other is NV_ERR_INSUFFICIENT_RESOURCES (0x1a).  The fake does the
 * same, and a client that makes a compute queue, a channel and a kernel (the
 * reservations of a CUDA context and a module load) passes it: the cards
 * refused a window address that was only 4 KiB aligned.
 */
static void
test_rm_fixed_rules(void)
{
	nvrm_client *cl = open_profile("discrete");
	nvrm_va_params v = { .size = sizeof(v), .bytes = 10 * 4096 };
	nvrm_vaspace_info vi;
	nvrm_compute *q = NULL;
	nvrm_compute_kernel_params kp = { .size = sizeof(kp), .name = "k",
	    .code = "code", .code_bytes = 4, .gprs = 8 };
	nvrm_compute_kernel *k = NULL;
	uint64_t base, va;

	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_OK);
	base = (vi.base + 128 * 1024 * 1024) & ~(uint64_t)(128 * 1024 - 1);
	/* a fixed address that is only 4 KiB aligned: refused as the RM does */
	v.fixed = base + 4096;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RM);
	CHECK(strstr(nvrm_client_errmsg(cl), "RM status 0x1a") != NULL);
	/* aligned to 128 KiB: taken; a block 4 KiB after it, where the library
	 * thinks there is room (it took 4 KiB) and the RM does not (it raised
	 * the first to 128 KiB: gvaspaceApplyDefaultAlignment): refused by the RM,
	 * which is what the cards did to the channel ring after the launch area;
	 * the granule 4 KiB makes the second address a legal one for the part, and
	 * the first block's raised size is what is in the way */
	v.fixed = base + 16 * 128 * 1024;	/* one above, so that the next sees it is not in the way */
	v.bytes = 4096;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	v.fixed = base;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	nvrm_fake_inject_va_granule(4096);
	v.fixed = base + 4096;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RM);
	CHECK(strstr(nvrm_client_errmsg(cl), "RM status 0x1a") != NULL);
	nvrm_fake_inject_va_granule(0);
	/* the next granule after it: taken */
	v.fixed = base + 128 * 1024;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	/* the injection takes a power of two of at least 4 KiB (or 0) and nothing else */
	CHECK_EQ(nvrm_fake_inject_va_granule(3), -1);
	CHECK_EQ(nvrm_fake_inject_va_granule(2048), -1);
	CHECK_EQ(nvrm_fake_inject_va_granule(6144), -1);
	/* the size unit is the big page size (64 KiB), not the granule: a 64 KiB
	 * block of a part whose granule is 4 KiB leaves the next 64 KiB free */
	v.fixed = base + 32 * 128 * 1024;
	v.bytes = 64 * 1024;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	nvrm_fake_inject_va_granule(4096);
	v.fixed = base + 32 * 128 * 1024 + 64 * 1024;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	CHECK_EQ(nvrm_fake_inject_va_granule(0), 0);
	/* a part whose granule is 2 MiB (a larger compression page): the same
	 * address, a multiple of 128 KiB only, is refused */
	nvrm_fake_inject_va_granule(2 * MIB);
	v.fixed = base + 4 * 128 * 1024;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RM);
	nvrm_fake_inject_va_granule(0);
	/* a reservation of the window with an alignment above the granule keeps
	 * its alignment */
	v.fixed = 0;
	v.alignment = 2 * MIB;
	v.limit = TWO_TO(40);
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	CHECK_EQ(va % (2 * MIB), 0);
	CHECK(va < TWO_TO(40) && va >= TWO_TO(40) - 256 * MIB);
	close_profile(cl);
	/* a part that said its granule: the GA106M card's is 64 KiB, so a fixed
	 * address that is a multiple of 64 KiB and not of the simulated 128 KiB
	 * is taken, and one that is only 4 KiB aligned is refused */
	cl = open_profile("ga106m");
	CHECK_EQ(nvrm_vaspace_info_get(cl, &vi), NVRM_OK);
	base = (vi.base + 128 * 1024 * 1024 + 64 * 1024) & ~(uint64_t)(64 * 1024 - 1);
	v = (nvrm_va_params){ .size = sizeof(v), .bytes = 4096 };
	v.fixed = base + 4096;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_E_RM);
	v.fixed = base;
	CHECK_EQ(nvrm_va_reserve(cl, &v, &va), NVRM_OK);
	close_profile(cl);
	/* the reservations of a context and a module load */
	cl = open_profile("discrete");
	CHECK_EQ(nvrm_compute_open(cl, nvrm_device_get(ctx, 0), &q), NVRM_OK);
	CHECK_EQ(nvrm_compute_kernel_create(q, &kp, &k), NVRM_OK);
	CHECK_EQ(nvrm_compute_kernel_destroy(k), NVRM_OK);
	CHECK_EQ(nvrm_compute_close(q), NVRM_OK);
	close_profile(cl);
}

int
main(void)
{
	test_class_limits();
	test_client_limits();
	test_params_compat();
	test_sem_pool_below_the_field();
	test_full_low_range();
	test_window_is_full();
	test_fixed_in_window();
	test_post_check_release_counted();
	test_space_too_small_for_the_window();
	test_fixed_keeps_its_address();
	test_backend_outside_the_space();
	test_backend_leaves_the_window_address();
	test_limits_beyond_the_window();
	test_rm_fixed_rules();
	return (t_done("va_limit"));
}
