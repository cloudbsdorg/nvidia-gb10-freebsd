/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * sem_pool_limit_test.c - the pool of semaphores is below 2^40: the host
 * class of Turing, Ampere and Ada holds 40 bits of semaphore address
 * (SEM_ADDR_HI_OFFSET 7:0, clc36f.h to clc56f.h), as does the report
 * semaphore of a compute launch.  An RM that places in a 57-bit space gives
 * a high address; the pool must still be where the field reaches.
 */
#include <stdint.h>
#include <stdlib.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_sem.h>

#include "nvrm_internal.h"
#include "t.h"
#include "fault_calloc.h"

enum { SLOTS = 64, ERR_MAX = 200 };

static void
test_pool_is_below_the_field(void)
{
	static const char *const profiles[] = { "discrete", "unified" };
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_open_opts oo = { .flags = NVRM_OPEN_ALLOW_MAP };
	nvrm_sem_pool_params p = { .slots = SLOTS };
	char err[ERR_MAX];
	unsigned i;

	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_VA_PLACEMENT", "high", 1);
	for (i = 0; i < sizeof(profiles) / sizeof(profiles[0]); i++) {
		nvrm_ctx *ctx = NULL;
		nvrm_client *cl = NULL;
		nvrm_sem_pool *pool = NULL;
		nvrm_sem_slot *slot = NULL;
		uint64_t va = 0;

		setenv("NVRM_FAKE_PROFILE", profiles[i], 1);
		CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
		CHECK_EQ(nvrm_client_open(nvrm_device_get(ctx, 0), &oo, &cl, err,
		    sizeof(err)), NVRM_OK);
		CHECK_EQ(nvrm_sem_pool_create(cl, &p, &pool), NVRM_OK);
		CHECK_EQ(nvrm_sem_pool_alloc(pool, &slot), NVRM_OK);
		CHECK_EQ(nvrm_sem_pool_slot_va(pool, slot, &va), NVRM_OK);
		CHECK(va != 0 && va + SLOTS * NVRM_SEM_SLOT_BYTES <= (1ULL << 40));
		nvrm_sem_pool_destroy(pool);
		nvrm_client_close(cl);
		nvrm_close(ctx);
	}
	unsetenv("NVRM_FAKE_VA_PLACEMENT");
}

int
main(void)
{
	test_pool_is_below_the_field();
	return (t_done("sem_pool_limit"));
}
