/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * va_limit_test.c - the address limits of the classes and the limit of a VA
 * reservation (NVRM_2.5).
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

int
main(void)
{
	test_class_limits();
	test_client_limits();
	test_params_compat();
	test_sem_pool_below_the_field();
	return (t_done("va_limit"));
}
