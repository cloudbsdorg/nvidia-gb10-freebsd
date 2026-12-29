/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cuda.h>
#include "t.h"

static const unsigned char gb206_uuid[16] = {
	0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
	0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01
};
static const unsigned char gb10_uuid[16] = {
	0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
	0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02
};

static void
check_abi_values(void)
{
	CHECK_EQ(CUDA_VERSION, 13000);
	CHECK_EQ(CUDA_NATIVE_VERSION, 100);
	/* CPD-OFF -- the published numeric values of the driver API codes: constants of the ABI, one line each; the runtime test lists other codes with other values */
	CHECK_EQ(CUDA_SUCCESS, 0);
	CHECK_EQ(CUDA_ERROR_INVALID_VALUE, 1);
	CHECK_EQ(CUDA_ERROR_OUT_OF_MEMORY, 2);
	CHECK_EQ(CUDA_ERROR_NOT_INITIALIZED, 3);
	CHECK_EQ(CUDA_ERROR_DEINITIALIZED, 4);
	CHECK_EQ(CUDA_ERROR_NO_DEVICE, 100);
	CHECK_EQ(CUDA_ERROR_INVALID_DEVICE, 101);
	CHECK_EQ(CUDA_ERROR_INVALID_CONTEXT, 201);
	CHECK_EQ(CUDA_ERROR_NOT_FOUND, 500);
	CHECK_EQ(CUDA_ERROR_NOT_SUPPORTED, 801);
	CHECK_EQ(CUDA_ERROR_UNKNOWN, 999);
	/* CPD-ON */
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, 1);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK, 8);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_WARP_SIZE, 10);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, 16);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_INTEGRATED, 18);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_PCI_BUS_ID, 33);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID, 34);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID, 50);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, 75);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, 76);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_PAGEABLE_MEMORY_ACCESS, 88);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH, 95);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_PAGEABLE_MEMORY_ACCESS_USES_HOST_PAGE_TABLES,
	    100);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN, 97);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, 102);
	CHECK_EQ(CU_GET_PROC_ADDRESS_SUCCESS, 0);
	CHECK_EQ(CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND, 1);
	CHECK_EQ(CU_GET_PROC_ADDRESS_VERSION_NOT_SUFFICIENT, 2);
	CHECK_EQ(CU_GET_PROC_ADDRESS_DEFAULT, 0);
	CHECK_EQ(CU_GET_PROC_ADDRESS_LEGACY_STREAM, 1);
	CHECK_EQ(CU_GET_PROC_ADDRESS_PER_THREAD_DEFAULT_STREAM, 2);
	CHECK_EQ(sizeof(CUuuid), 16);
}

static void
check_attribute(CUdevice dev, CUdevice_attribute attribute, int expected)
{
	int value = -777;

	CHECK_EQ(cuDeviceGetAttribute(&value, attribute, dev), CUDA_SUCCESS);
	CHECK_EQ(value, expected);
}

#include "api_core_checks.h"
#include "api_device_cases.h"

struct thread_case {
	CUdevice dev;
	CUcontext expected;
	CUresult retain_result;
	CUresult set_result;
	CUresult get_result;
	CUresult release_result;
	CUcontext retained;
	CUdevice from_ctx;
	int initial_was_null;
};

static void *
context_thread(void *arg)
{
	struct thread_case *tc = arg;
	CUcontext current = (CUcontext)&current;

	tc->initial_was_null = 0;
	if (cuCtxGetCurrent(&current) == CUDA_SUCCESS && current == NULL)
		tc->initial_was_null = 1;
	tc->retain_result = cuDevicePrimaryCtxRetain(&tc->retained, tc->dev);
	tc->set_result = cuCtxSetCurrent(tc->retained);
	tc->get_result = cuCtxGetDevice(&tc->from_ctx);
	tc->release_result = cuDevicePrimaryCtxRelease(tc->dev);
	return (NULL);
}

static int
threads_test(void)
{
	struct thread_case a, b;
	CUcontext c0 = NULL, c1 = NULL, current = NULL;
	CUdevice dev = -1;
	pthread_t thread;
	int count = 0;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, 2);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&c0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&c1, 1), CUDA_SUCCESS);
	CHECK(c0 != NULL && c1 != NULL && c0 != c1);
	CHECK_EQ(cuCtxSetCurrent(c0), CUDA_SUCCESS);

	memset(&a, 0, sizeof(a));
	a.dev = 1;
	a.expected = c1;
	a.from_ctx = -1;
	CHECK_EQ(pthread_create(&thread, NULL, context_thread, &a), 0);
	CHECK_EQ(pthread_join(thread, NULL), 0);
	CHECK_EQ(a.initial_was_null, 1);
	CHECK_EQ(a.retain_result, CUDA_SUCCESS);
	CHECK(a.retained == a.expected);
	CHECK_EQ(a.set_result, CUDA_SUCCESS);
	CHECK_EQ(a.get_result, CUDA_SUCCESS);
	CHECK_EQ(a.from_ctx, 1);
	CHECK_EQ(a.release_result, CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == c0);
	CHECK_EQ(cuCtxGetDevice(&dev), CUDA_SUCCESS);
	CHECK_EQ(dev, 0);

	memset(&b, 0, sizeof(b));
	b.dev = 0;
	b.expected = c0;
	b.from_ctx = -1;
	CHECK_EQ(pthread_create(&thread, NULL, context_thread, &b), 0);
	CHECK_EQ(pthread_join(thread, NULL), 0);
	CHECK_EQ(b.initial_was_null, 1);
	CHECK_EQ(b.retain_result, CUDA_SUCCESS);
	CHECK(b.retained == b.expected);
	CHECK_EQ(b.set_result, CUDA_SUCCESS);
	CHECK_EQ(b.get_result, CUDA_SUCCESS);
	CHECK_EQ(b.from_ctx, 0);
	CHECK_EQ(b.release_result, CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == c0);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(1), CUDA_SUCCESS);
	return (t_done("api contexts across two threads"));
}

#include "api_init_observer_cases.h"

/* Many threads call cuInit and cuDeviceGetCount at once, again and again.
 * Every thread must see the same device count: the registry data is
 * published before a reader can see that the initialization completed.
 * Every round runs in a child process, so every round initializes a
 * registry of its own: the registry of one process is initialized once, and
 * a second round in the same process would only call the completed one. */
#define INIT_STRESS_THREADS 32
#define INIT_STRESS_ROUNDS 200

struct stress_case {
	CUresult init;
	CUresult count_result;
	int count;
	int index;
};

/* A test-only switch: it makes one thread of a round see a device count that
 * the other threads do not see.  The round fails, and the failure has to
 * reach the parent through the exit status of the child: a child that exits
 * with the status of success hides the failure. */
static int
stress_count_disturbed(void)
{
	const char *value = getenv("CUDA_NATIVE_TEST_STRESS_DISTURB");

	return (value != NULL && *value != '\0');
}

static void *
stress_thread(void *arg)
{
	struct stress_case *sc = arg;

	sc->init = cuInit(0);
	sc->count_result = cuDeviceGetCount(&sc->count);
	if (stress_count_disturbed() && sc->index == 0 && sc->count > 0)
		sc->count++;
	return (NULL);
}

/* One round: the threads call cuInit at once and must all see the same
 * device count, and that count must be the number of devices the selection
 * names.  The round counts the threads that saw another count and returns
 * that number: the result of the round is a fact of the round itself and
 * does not depend on the counter of the checks of the framework, so a
 * child process can report it in its exit status. */
static int
stress_round(void)
{
	struct stress_case cases[INIT_STRESS_THREADS];
	pthread_t threads[INIT_STRESS_THREADS];
	int i, first, mismatched = 0;

	memset(cases, 0, sizeof(cases));
	/* Time: O(threads); Space: O(1). */
	for (i = 0; i < INIT_STRESS_THREADS; i++) {
		cases[i].index = i;
		CHECK_EQ(pthread_create(&threads[i], NULL, stress_thread,
		    &cases[i]), 0);
	}
	first = -1;
	/* Time: O(threads); Space: O(1). */
	for (i = 0; i < INIT_STRESS_THREADS; i++) {
		CHECK_EQ(pthread_join(threads[i], NULL), 0);
		CHECK_EQ(cases[i].init, CUDA_SUCCESS);
		CHECK_EQ(cases[i].count_result, CUDA_SUCCESS);
		if (first == -1)
			first = cases[i].count;
		/* Every thread sees the same device count, and that count
		 * is the number of the devices the selection names. */
		if (cases[i].count != first || cases[i].count != 2)
			mismatched++;
	}
	return (mismatched);
}

static int
init_stress_test(void)
{
	unsigned round;
	pid_t pid;
	int status, rc;

	/* Time: O(rounds * threads); Space: O(threads). */
	for (round = 0; round < INIT_STRESS_ROUNDS; round++) {
		/* A child process has a registry of its own, so this round
		 * initializes it for the first time. */
		pid = fork();
		if (pid < 0) {
			CHECK(pid >= 0);
			break;
		}
		if (pid == 0) {
			/* The registry of this process was never
			 * initialized: the reason says so before the
			 * first cuInit. */
			CHECK_EQ(cudaNativeInitFailureReason(),
			    CUDA_NATIVE_INIT_NOT_ATTEMPTED);
			/* The child has its own checks and its own failure
			 * count: the parent sees only the exit status, so
			 * a failure of the child has to be in it.  The result
			 * of the round is checked, and the check is the one
			 * source of the failure: it counts the failure, so
			 * the exit status reads the count of the checks
			 * and nothing else. */
			rc = stress_round();
			CHECK_EQ(rc, 0);
			fflush(NULL);
			_exit(t_fails == 0 ? 0 : 1);
		}
		CHECK_EQ(waitpid(pid, &status, 0), pid);
		CHECK(WIFEXITED(status));
		CHECK(!WIFSIGNALED(status));
		CHECK_EQ(WEXITSTATUS(status), 0);
	}
	return (t_done("api concurrent cuInit and count, 32 threads, 200 rounds"));
}

#include "api_provider_cases.h"
#include "api_memory_cases.h"


/* The backend name follows the calling process's environment, so the manual
 * cannot describe it as process-independent. */
static int
backend_name_test(void)
{
	const char *name;

	CHECK_EQ(unsetenv("CUDA_NATIVE_BACKEND"), 0);
	name = cudaNativeGetBackendName();
	CHECK_STR(name, "nvrm");
	CHECK_EQ(setenv("CUDA_NATIVE_BACKEND", "fake", 1), 0);
	name = cudaNativeGetBackendName();
	CHECK_STR(name, "fake");
	CHECK_EQ(setenv("CUDA_NATIVE_BACKEND", "nvrm", 1), 0);
	name = cudaNativeGetBackendName();
	CHECK_STR(name, "nvrm");
	return (t_done("api backend name follows the calling environment"));
}

static int
failed_init_test(CUresult expected, const char *name)
{
	int count = -1;

	CHECK_EQ(cuInit(0), expected);
	CHECK_EQ(cuDeviceGetCount(&count), expected);
	CHECK_EQ(count, -1);
	CHECK_EQ(setenv("CUDA_NATIVE_BACKEND", "fake", 1), 0);
	CHECK_EQ(setenv("CUDA_NATIVE_FAKE_PROFILE", "gb206", 1), 0);
	CHECK_EQ(cuInit(0), expected);
	CHECK_EQ(cuDeviceGetCount(&count), expected);
	CHECK_EQ(count, -1);
	return (t_done(name));
}

/* The registry refuses a selection that names more devices than it holds,
 * and it names the reason of the refusal.  The test runs with such a
 * selection in the environment: the count of the provider is above the
 * limit of the registry, so the initialization fails before the filter is
 * applied. */
static int
limit_refusal_test(void)
{
	CUresult result;
	cudaNativeInitReason reason;
	int count = -1;

	result = cuInit(0);
	reason = cudaNativeInitFailureReason();
	printf("init %d\n", (int)result);
	printf("reason %s\n", reason_name(reason));
	CHECK_EQ(result, CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(reason, CUDA_NATIVE_INIT_PROVIDER_DEVICE_LIMIT);
	/* The count of the devices is not reported after a refusal. */
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(count, -1);
	return (t_done("api refuses a selection over the limit of the registry"));
}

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
