/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * arch_floor_test.c - the main file of the behavioural test of
 * driver/core/archfloor/nv_arch_floor.c against the fake kernel interfaces of
 * fake_kpi.h.  It is built three times by tests/arch_floor_test.sh: with the
 * machine architecture of <machine/param.h> (the default), with "amd64" and
 * with "aarch64".
 *
 * The concerns are one file each.  The order below is load-bearing: each part
 * uses what the parts before it define, and no part compiles on its own.
 */
#include "arch_floor_test_kpi.c"
#include "arch_floor_test_helpers.c"
#include "arch_floor_test_decide.c"
#include "arch_floor_test_refusals.c"
#include "arch_floor_test_map.c"
#include "arch_floor_test_enforce.c"
#include "arch_floor_test_tunable.c"

int
main(void)
{
	struct sysctl_oid parent;
	struct sysctl_ctx_list ctx;

	setvbuf(stdout, NULL, _IOLBF, 0);
	(void)signal(SIGSEGV, segv_handler);
	memset(&parent, 0, sizeof(parent));
	nv_arch_floor_sysctl_init(&ctx, &parent);
	check_int("no refused devices at first", get_int("flagged_count"), 0);
	check_str("flagged is empty at first", get_flagged(), "");
	check_int("the floor is not enforced by default",
	    get_int("enforce_floor"), 0);
	/*
	 * The rest of the tests run with the floor enforced: that is the
	 * behaviour the driver has when the refusal has been proven.
	 * test_enforce() covers the other mode.
	 */
	if (find_oid("enforce_floor") != NULL)
		*find_oid("enforce_floor")->int_ptr = 1;

	test_pure_decide();
	test_pure_format();

	test_accept("GA102", 0x2204, BOOT42(0x17, 2), 1);
	test_accept("AD102", 0x2684, BOOT42(0x19, 2), 1);
	test_accept("GB206", 0x2d04, BOOT42(0x1b, 6), 1);
	test_accept("GB10", 0x2e12, BOOT42(0x1b, 0xb), 1);
	test_accept("datacentre GB10x", 0x2901, BOOT42(0x1a, 0), 1);
	check_int("accepted devices recorded nothing", get_int("flagged_count"),
	    0);
	check_str("flagged still empty", get_flagged(), "");
	check_int("accepted devices logged nothing", fake_log_count, 0);

	/*
	 * The tests of the read and of the floor's switch come before the
	 * ones that fill the flagged list: they read the list, and it has
	 * to have room.
	 */
	test_short_bar();
	test_map_fails();
	test_map_attribute();
	test_enforce();
	test_enforce_off_other_refusals();
	test_tunable();
	test_overflow_verdict();
	/* the tests below count the log lines from the first one */
	fake_log_count = 0;

	test_flagged_buffer();

	test_refusals();
	test_refusals_decode();
	test_ga100();
	test_reprobe();
	test_overflow();
	test_sysctls();

	check_int("fake KPI failures", fake_failures, 0);
	if (test_failures != 0) {
		printf("arch_floor_test: FAIL (%d of %d checks)\n", test_failures,
		    checks);
		return (1);
	}
	printf("arch_floor_test: ok (%d checks, machine=%s)\n", checks,
	    NV_ARCH_FLOOR_MACHINE);
	return (0);
}
