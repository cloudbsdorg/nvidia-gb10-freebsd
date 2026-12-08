/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gpu_access_harness.c - the main file of the harness: it runs the REAL GPU
 * access check and the REAL wired memory accounting
 * (driver/core/gpu-access/nvga_glue.c, or a mutant of it) in userland against
 * fakes of the kernel (tests/data/nvga_fakes.h).
 *
 * The state is read the way a user reads it: through the sysctls the glue
 * registered.  One scenario per run, so every scenario starts with a clean
 * state.
 *
 * Run: gpu_access_harness <scenario>
 * Exit 0 only when the scenario holds.
 *
 * The concerns are one file each.  The order below is load-bearing: each part
 * uses what the parts before it define, and no part compiles on its own.
 */
#include "gpu_access_harness_fakes.c"
#include "gpu_access_harness_helpers.c"
#include "gpu_access_harness_access.c"
#include "gpu_access_harness_nodes.c"
#include "gpu_access_harness_slots.c"
#include "gpu_access_harness_sysctl.c"
#include "gpu_access_harness_adversarial.c"
#include "gpu_access_harness_kacct.c"
#include "gpu_access_harness_followup.c"
#include "gpu_access_harness_clients.c"

int
main(int argc, char **argv)
{
	const char *name;
	size_t i;

	if (argc < 2) {
		printf("usage: %s <scenario>\n", argv[0]);
		return (2);
	}
	name = argv[1];
	setup();
	for (i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(name, scenarios[i].name) == 0)
			break;
	}
	if (i == sizeof(scenarios) / sizeof(scenarios[0])) {
		printf("unknown scenario %s\n", name);
		return (2);
	}
	scenarios[i].run();

	/*
	 * An allocation that can wait sleeps, and a thread that sleeps while
	 * it holds a mutex panics the kernel.  Nothing may be allocated while
	 * the driver's lock is held.
	 */
	CHECK(nvga_fake_malloc_under_lock == 0,
	    "%d allocation(s) were made while the lock was held",
	    nvga_fake_malloc_under_lock);
	CHECK(nvga_fake_mtx_held == 0, "the lock was not released (%d)",
	    nvga_fake_mtx_held);
	CHECK(nvga_fake_mtx_unmade == 0,
	    "the lock was used %d time(s) before it was made",
	    nvga_fake_mtx_unmade);
	CHECK(nvga_fake_prison_holds == 0, "%d hold(s) on a jail were not given back",
	    nvga_fake_prison_holds);

	if (fails != 0) {
		printf("FAIL %d check(s) in %s\n", fails, name);
		return (1);
	}
	printf("ok %s\n", name);
	return (0);
}
