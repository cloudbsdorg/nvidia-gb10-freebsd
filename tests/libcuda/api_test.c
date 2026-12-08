/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test.c - the main unit of the api_test program: the dispatch of the
 * modes.  Every mode is a test of a unit of its own, and this file names
 * them and hands the arguments to the one the first argument names.
 */
#include <stdio.h>
#include <string.h>

#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

/* The usage the mode table of main() prints. */
static int mode_usage(void);

static int
mode_usage(void)
{
	fprintf(stderr, "usage: api_test core|native-queries|profiles|threads|"
	    "init-race|init-stress|init-observer|init-reason|preinit-reason|"
	    "providers|limit-refusal|provider-race|"
	    "proc-preinit|proc-version|proc-from-stdin|attribute-error|"
	    "visibility-cap|nvrm|nvrm-absent|memory|backend-name|"
	    "bad-backend|bad-profile|bad-visibility|uuid-error|"
	    "order [NAME ...]|uuid-order [UUID ...]\n");
	return (2);
}

#define	DEFINE_SIMPLE_MODE(name, test)					\
	static int							\
	name(int argc, char **argv)					\
	{								\
		(void)argv;						\
		if (argc != 2)						\
			return (mode_usage());				\
		return (test());					\
	}

DEFINE_SIMPLE_MODE(core_mode, core_test)
DEFINE_SIMPLE_MODE(native_queries_mode, native_queries_test)
DEFINE_SIMPLE_MODE(profiles_mode, profiles_test)
DEFINE_SIMPLE_MODE(threads_mode, threads_test)
DEFINE_SIMPLE_MODE(init_race_mode, init_race_test)
DEFINE_SIMPLE_MODE(init_stress_mode, init_stress_test)
DEFINE_SIMPLE_MODE(init_observer_mode, init_observer_test)
DEFINE_SIMPLE_MODE(provider_race_mode, provider_race_test)
DEFINE_SIMPLE_MODE(providers_mode, providers_test)
DEFINE_SIMPLE_MODE(limit_refusal_mode, limit_refusal_test)
DEFINE_SIMPLE_MODE(init_reason_mode, init_reason_test)
DEFINE_SIMPLE_MODE(preinit_reason_mode, preinit_reason_test)
DEFINE_SIMPLE_MODE(proc_preinit_mode, proc_preinit_test)
DEFINE_SIMPLE_MODE(proc_version_mode, proc_version_test)
DEFINE_SIMPLE_MODE(proc_from_stdin_mode, proc_from_stdin_test)
DEFINE_SIMPLE_MODE(attribute_error_mode, attribute_error_test)
DEFINE_SIMPLE_MODE(visibility_cap_mode, visibility_cap_test)
DEFINE_SIMPLE_MODE(nvrm_mode, nvrm_test)
DEFINE_SIMPLE_MODE(nvrm_absent_mode, nvrm_absent_test)
DEFINE_SIMPLE_MODE(memory_mode, memory_test)
DEFINE_SIMPLE_MODE(backend_name_mode, backend_name_test)

static int
failed_init_mode(int argc, char **argv)
{
	CUresult expected = CUDA_ERROR_INVALID_VALUE;
	const char *name = "api unknown backend";

	if (argc != 2)
		return (mode_usage());
	if (strcmp(argv[1], "bad-profile") == 0)
		name = "api unknown fake profile";
	else if (strcmp(argv[1], "bad-visibility") == 0)
		name = "api visibility list exceeds 64 entries";
	else if (strcmp(argv[1], "uuid-error") == 0) {
		expected = CUDA_ERROR_UNKNOWN;
		name = "api UUID provider failure is persistent";
	}
	return (failed_init_test(expected, name));
}

static int
order_mode(int argc, char **argv)
{
	return (order_test(argc - 2, argv + 2,
	    strcmp(argv[1], "uuid-order") == 0));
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
		{ "native-queries", native_queries_mode },
		{ "profiles", profiles_mode },
		{ "threads", threads_mode },
		{ "init-race", init_race_mode },
		{ "init-stress", init_stress_mode },
		{ "init-observer", init_observer_mode },
		{ "provider-race", provider_race_mode },
		{ "init-reason", init_reason_mode },
		{ "preinit-reason", preinit_reason_mode },
		{ "providers", providers_mode },
		{ "limit-refusal", limit_refusal_mode },
		{ "proc-preinit", proc_preinit_mode },
		{ "proc-version", proc_version_mode },
		{ "proc-from-stdin", proc_from_stdin_mode },
		{ "attribute-error", attribute_error_mode },
		{ "visibility-cap", visibility_cap_mode },
		{ "nvrm", nvrm_mode },
		{ "nvrm-absent", nvrm_absent_mode },
		{ "memory", memory_mode },
		{ "backend-name", backend_name_mode },
		{ "bad-backend", failed_init_mode },
		{ "bad-profile", failed_init_mode },
		{ "bad-visibility", failed_init_mode },
		{ "uuid-error", failed_init_mode },
		{ "order", order_mode },
		{ "uuid-order", order_mode }
	};
	size_t i;

	/* The helper of the counters is called by the units that hold the
	 * checks; this unit holds none, and the name is taken here so that
	 * the helper of the header is not reported as unused in it. */
	(void)&t_done;
	if (argc >= 2) {
		/* Time: O(modes); Space: O(1). */
		for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
			if (strcmp(argv[1], modes[i].name) == 0)
				return (modes[i].handler(argc, argv));
		}
	}
	/* CPD-ON */
	return (mode_usage());
}
