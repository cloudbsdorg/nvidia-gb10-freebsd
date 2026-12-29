/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Provider selection, device attributes and native discovery cases.
 * Included by api_test.c to share its test state.
 */
#ifndef LIBCUDA_API_PROVIDER_CASES_H_
#define LIBCUDA_API_PROVIDER_CASES_H_

/* The provider that is in use, read while the first initialization runs.
 * The getter and the selection of the provider must not race: the answer is
 * either no provider or a registered one, and the thread sanitizer of the
 * build sees no race between the reader and the initialization. */
#define PROVIDER_RACE_MAX_READS 20000000

struct provider_race_case {
	CUresult init_result;
	int observations;
	int unknown;
};

static pthread_mutex_t provider_race_lock = PTHREAD_MUTEX_INITIALIZER;
static int provider_race_done;

static void *
provider_race_init_thread(void *arg)
{
	struct provider_race_case *race = arg;

	race->init_result = cuInit(0);
	/* The initialization is over: the reader may stop.  The flag is
	 * written under the lock, so the reader and this thread do not race
	 * over it either. */
	pthread_mutex_lock(&provider_race_lock);
	provider_race_done = 1;
	pthread_mutex_unlock(&provider_race_lock);
	return (NULL);
}

static void *
provider_race_reader_thread(void *arg)
{
	struct provider_race_case *race = arg;
	const char *name;
	int i, done;

	/* Time: O(reads); Space: O(1). */
	for (i = 0; i < PROVIDER_RACE_MAX_READS; i++) {
		name = cudaNativeProviderInUse();
		if (name != NULL) {
			race->observations++;
			/* The answer names a provider the library knows:
			 * a name that the library does not know would be
			 * a torn or a stale answer. */
			if (!cudaNativeProviderKnown(name))
				race->unknown++;
		}
		/* The reader stops when the initialization is over, so the
		 * two threads are in flight together.  The flag is read
		 * under the lock. */
		if ((i & 63) == 0) {
			pthread_mutex_lock(&provider_race_lock);
			done = provider_race_done;
			pthread_mutex_unlock(&provider_race_lock);
			if (done)
				break;
		}
	}
	return (NULL);
}

static int
provider_race_test(void)
{
	struct provider_race_case race;
	pthread_t initializer, reader;
	const char *name;

	memset(&race, 0, sizeof(race));
	provider_race_done = 0;
	/* The reader reads first: it is reading while the initialization
	 * selects the provider and publishes it. */
	CHECK_EQ(pthread_create(&reader, NULL, provider_race_reader_thread,
	    &race), 0);
	CHECK_EQ(pthread_create(&initializer, NULL, provider_race_init_thread,
	    &race), 0);
	CHECK_EQ(pthread_join(initializer, NULL), 0);
	CHECK_EQ(pthread_join(reader, NULL), 0);
	CHECK_EQ(race.init_result, CUDA_SUCCESS);
	/* Every answer of the reader was a provider the library knows. */
	CHECK_EQ(race.unknown, 0);
	CHECK(race.observations > 0);
	/* The provider that is in use after the initialization is the one
	 * the registry selected. */
	name = cudaNativeProviderInUse();
	CHECK(name != NULL);
	if (name != NULL)
		CHECK(cudaNativeProviderKnown(name));
	return (t_done("api provider in use under a concurrent initialization"));
}

/* The names the library reports.  A caller and a test take the provider and
 * the profile lists from here, not from a literal of their own. */
static int mode_usage(void);

static int
providers_test(void)
{
	const char *name;
	unsigned i, count;
	char hint[256];

	count = cudaNativeProviderCount();
	for (i = 0; i < count; i++) {
		name = cudaNativeProviderName(i);
		printf("provider %s\n", name);
		printf("%s %s\n", cudaNativeProviderTakesFakeProfiles(name) ?
		    "synthetic" : "native", name);
	}
	if (cudaNativeProviderHint(cudaNativeDefaultBackend(), hint,
	    sizeof(hint)))
		printf("hint %s\n", hint);
	count = cudaNativeFakeProfileCount();
	for (i = 0; i < count; i++)
		printf("profile %s\n", cudaNativeFakeProfileName(i));
	printf("default-profile %s\n", cudaNativeFakeProfileDefault());
	printf("default-backend %s\n", cudaNativeDefaultBackend());
	/* The provider that is in use: before the first initialization
	 * attempt there is none. */
	name = cudaNativeProviderInUse();
	printf("provider-in-use %s\n", name != NULL ? name : "none");
	return (0);
}

/* The reason of the first initialization attempt, as a stable name. */
static const char *
reason_name(cudaNativeInitReason reason)
{
	switch (reason) {
	case CUDA_NATIVE_INIT_OK:
		return ("ok");
	case CUDA_NATIVE_INIT_UNKNOWN_PROVIDER:
		return ("unknown-provider");
	case CUDA_NATIVE_INIT_DEVICE_LIMIT:
		return ("device-limit");
	case CUDA_NATIVE_INIT_PROVIDER_UNSUPPORTED:
		return ("provider-unsupported");
	case CUDA_NATIVE_INIT_PROVIDER_DEVICE_LIMIT:
		return ("provider-device-limit");
	case CUDA_NATIVE_INIT_NOT_ATTEMPTED:
		return ("not-attempted");
	default:
		return ("provider-error");
	}
}

static int
init_reason_test(void)
{
	const char *provider;

	(void)cuInit(0);
	printf("reason %s\n", reason_name(cudaNativeInitFailureReason()));
	/* The provider that is in use is the one the registry selected, not
	 * the name the environment held. */
	provider = cudaNativeProviderInUse();
	printf("provider-in-use %s\n", provider != NULL ? provider : "none");
	return (0);
}

/* The reason before any initialization attempt: it is its own state and it
 * is not the state of a successful initialization. */
static int
preinit_reason_test(void)
{
	printf("reason %s\n", reason_name(cudaNativeInitFailureReason()));
	return (0);
}

static int
attribute_error_test(void)
{
	static const CUdevice_attribute attributes[] = {
		CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK,
		CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK,
		CU_DEVICE_ATTRIBUTE_WARP_SIZE,
		CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT,
		CU_DEVICE_ATTRIBUTE_INTEGRATED,
		CU_DEVICE_ATTRIBUTE_PCI_BUS_ID,
		CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID,
		CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID,
		CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR,
		CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR,
		CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH,
		CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN,
		CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED
	};
	size_t i;
	int value;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	/* Time: O(attributes); Space: O(1). */
	for (i = 0; i < sizeof(attributes) / sizeof(attributes[0]); i++) {
		value = 4242;
		CHECK_EQ(cuDeviceGetAttribute(&value, attributes[i], 42),
		    CUDA_ERROR_INVALID_DEVICE);
		CHECK_EQ(value, 4242);
	}
	value = 4242;
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH, 0), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(value, 4242);
	value = 4242;
	CHECK_EQ(cuDeviceGetAttribute(&value, (CUdevice_attribute)99999, 0),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(value, 4242);
	return (t_done("api attribute failures preserve the output"));
}

static int
visibility_cap_test(void)
{
	int count = -1;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, 64);
	return (t_done("api visibility accepts exactly 64 entries"));
}

/* The public CUDA execution model uses a 32-thread warp. */
enum { NVRM_WARP_THREADS = 32, NVRM_ATTRIBUTE_UNWRITTEN = -1 };

static int
nvrm_test(void)
{
	int count = -1;
	CUdevice device = -1;
	CUuuid uuid;
	char name[128];
	size_t bytes = 0;
	int value = 0;

	/* The native provider discovers its devices through the resource manager. */
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK(count > 0);
	CHECK_EQ(cuDeviceGet(&device, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetName(name, sizeof(name), device), CUDA_SUCCESS);
	CHECK(name[0] != '\0');
	CHECK_EQ(cuDeviceGetUuid(&uuid, device), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceTotalMem(&bytes, device), CUDA_SUCCESS);
	CHECK(bytes > 0);
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, device), CUDA_SUCCESS);
	CHECK(value > 0);
	check_attribute(device, CU_DEVICE_ATTRIBUTE_WARP_SIZE,
	    NVRM_WARP_THREADS);
	/* The opt-in shared memory limit is unavailable on this provider. */
	value = NVRM_ATTRIBUTE_UNWRITTEN;
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN, device),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(value, NVRM_ATTRIBUTE_UNWRITTEN);
	CHECK(cudaNativeFailureReason()[0] != '\0');
	return (t_done("api nvrm provider"));
}

/* The native provider without the native library: the library says that
 * the library it needs is not there, and it does not pretend to have a
 * device. */
static int
nvrm_absent_test(void)
{
	int count = -1;

	CHECK_EQ(cuInit(0), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(cudaNativeFailureReason()[0] != '\0');
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(count, -1);
	return (t_done("api nvrm provider without the native library"));
}

#endif
