/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_mem_test_gap_cases.h - a reservation that must lie below a limit: the RM
 * is told the limit as the top of the range of the allocation, and a limit
 * at or above the end of the space leaves the range as it is.  Included by
 * rm_mem_test.c, in order; not a file of its own.
 */

static void
test_reserve_below_limit(void)
{
	nvrm_va_params p = { .bytes = 1 * MiB };
	nvrm_client *cl;
	uint64_t va, limit, full_hi;

	up();
	cl = client(0);
	/* no limit: the whole range the client has; its top is what a limit at
	 * or above the end must leave alone */
	CHECK_EQ(nvrm_va_reserve(cl, &p, &va), NVRM_OK);
	full_hi = M.last_alloc.rangeHi;
	CHECK(full_hi > M.va_base);
	/* the limit is the first address the reservation may not use */
	limit = M.va_base + (full_hi - M.va_base) / 2;
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, limit, &va), NVRM_OK);
	CHECK((M.last_alloc.flags & NVOS32_ALLOC_FLAGS_USE_BEGIN_END) != 0);
	CHECK_EQ(M.last_alloc.rangeLo, M.va_base);
	CHECK_EQ(M.last_alloc.rangeHi, limit - 1);
	CHECK(va + p.bytes <= limit);
	/* a limit above the end of the range (the end is 2^40, the limit of the low
	 * window) is no limit for the RM */
	CHECK_EQ(nvrm_va_reserve_below(cl, &p, full_hi + 2, &va), NVRM_OK);
	CHECK_EQ(M.last_alloc.rangeHi, full_hi);
	nvrm_client_close(cl);
	down("reserve below limit");
}
