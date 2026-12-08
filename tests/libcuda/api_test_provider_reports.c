/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_provider_reports.c - what the library reports about its
 * providers and about the reason of an initialization: the names of the
 * providers and of the profiles, the reason of the first initialization
 * attempt and the refusal of a selection over the limit of the registry.
 */
#include <stdio.h>
#include <stdlib.h>

#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

/* The names the library reports.  A caller and a test take the provider and
 * the profile lists from here, not from a literal of their own. */
int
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

int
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
int
preinit_reason_test(void)
{
	printf("reason %s\n", reason_name(cudaNativeInitFailureReason()));
	return (0);
}

/* The registry refuses a selection that names more devices than it holds,
 * and it names the reason of the refusal.  The test runs with such a
 * selection in the environment: the count of the provider is above the
 * limit of the registry, so the initialization fails before the filter is
 * applied. */
int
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
