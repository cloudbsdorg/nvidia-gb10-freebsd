/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test.c - the main file of the native CUDA runtime test: lib/libcudart
 * against the fake backend of libcuda.  Every entry point of the runtime is
 * called here, the error paths with it, and the thread-local error state is
 * checked with two threads that fail apart.
 *
 * The concerns are one file each.  The order below is load-bearing: each part
 * uses what the parts before it define, and no part compiles on its own.
 */
#include "api_test_support.c"
#include "api_test_core.c"
#include "api_test_devices.c"
#include "api_test_host.c"
#include "api_test_threads.c"
#include "api_test_registration.c"
#include "api_test_memory.c"
#include "api_test_launch.c"
#include "api_test_container.c"

static int
usage(void)
{
	fprintf(stderr, "usage: api_test MODE\n");
	fprintf(stderr, "modes: core devices not-supported host-copy "
	    "driver-down thread-errors registration memory memory-errors "
	    "launch-errors container\n");
	return (2);
}

int
main(int argc, char **argv)
{
	/* CPD-OFF -- the dispatch of a test program on its first argument: the table of modes is the data of each program, and a shared dispatcher would hide which modes a program has */
	struct mode {
		const char *name;
		int (*handler)(int argc, char **argv);
	};
	static const struct mode modes[] = {
		{ "core", core_mode },
		{ "devices", devices_mode },
		{ "not-supported", not_supported_mode },
		{ "host-copy", host_copy_mode },
		{ "driver-down", driver_down_mode },
		{ "thread-errors", thread_errors_mode },
		{ "registration", registration_mode },
		{ "memory", memory_mode },
		{ "memory-errors", memory_errors_mode },
		{ "launch-errors", launch_errors_mode },
		{ "container", container_mode }
	};
	size_t i;

	if (argc >= 2) {
		/* Time: O(modes); Space: O(1). */
		for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++)
			if (strcmp(argv[1], modes[i].name) == 0)
				return (modes[i].handler(argc, argv));
	}
	/* CPD-ON */
	return (usage());
}
