/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_native_queries.c - the native-queries mode of the api_test
 * program: the queries the library answers from its own tables, before any
 * initialization runs.
 */
#include <string.h>

#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

/* The native queries answer from the library's tables and do not start the
 * initialization: a device query after them still reports that the library is
 * not initialized. */
int
native_queries_test(void)
{
	const char *name, *synthetic = NULL;
	char hint[256], exact[256];
	size_t need;
	unsigned i, count, plain = 0;
	int count_devices = -1;

	/* The provider table is what the library reports: the test carries no
	 * provider name of its own. */
	count = cudaNativeProviderCount();
	CHECK(count > 0);
	for (i = 0; i < count; i++) {
		name = cudaNativeProviderName(i);
		CHECK(name != NULL);
		CHECK(cudaNativeProviderKnown(name) != 0);
		if (cudaNativeProviderTakesFakeProfiles(name))
			synthetic = name;
		else
			plain++;
	}
	/* One provider takes the fake profiles; the others take none. */
	CHECK(synthetic != NULL);
	CHECK(plain == count - 1);
	CHECK(cudaNativeProviderKnown("not-a-provider") == 0);
	CHECK(cudaNativeProviderTakesFakeProfiles("not-a-provider") == 0);
	CHECK(cudaNativeProviderName(count) == NULL);
	CHECK(cudaNativeDefaultBackend() != NULL);
	/* The advice for a provider the library cannot use names that provider
	 * and the one to use instead, so a caller needs no provider name of
	 * its own.  It is written whole or not at all: a buffer that cannot
	 * hold all of it gets nothing, so a caller never reads a truncated
	 * remedy as if it were the whole one. */
	for (i = 0; i < count; i++) {
		name = cudaNativeProviderName(i);
		if (cudaNativeProviderTakesFakeProfiles(name))
			continue;
		CHECK(cudaNativeProviderHint(name, hint, sizeof(hint)) != 0);
		CHECK(strstr(hint, name) != NULL);
		CHECK(strstr(hint, synthetic) != NULL);
		need = strlen(hint);
		CHECK(need + 1 <= sizeof(hint));
		/* One byte too small: the advice does not fit, so the
		 * caller's buffer keeps what it had. */
		memset(hint, 'S', sizeof(hint));
		CHECK(cudaNativeProviderHint(name, hint, need) == 0);
		CHECK(hint[0] == 'S');
		/* Exactly the size of the advice: it is written whole. */
		memset(exact, 0, sizeof(exact));
		CHECK(cudaNativeProviderHint(name, exact, sizeof(exact)) != 0);
		memset(hint, 'S', sizeof(hint));
		CHECK(cudaNativeProviderHint(name, hint, need + 1) != 0);
		CHECK(strcmp(hint, exact) == 0);
	}
	/* A provider with no advice, an unknown name and a null buffer get
	 * nothing written and a zero answer. */
	memset(hint, 'S', sizeof(hint));
	CHECK(cudaNativeProviderHint(synthetic, hint, sizeof(hint)) == 0);
	CHECK(hint[0] == 'S');
	memset(hint, 'S', sizeof(hint));
	CHECK(cudaNativeProviderHint("not-a-provider", hint, sizeof(hint)) == 0);
	CHECK(hint[0] == 'S');
	CHECK(cudaNativeProviderHint(NULL, hint, sizeof(hint)) == 0);
	CHECK(cudaNativeProviderHint("fake", NULL, 0) == 0);
	CHECK(cudaNativeFakeProfileCount() > 0);
	CHECK(cudaNativeFakeProfileName(0) != NULL);
	CHECK(cudaNativeFakeProfileName(cudaNativeFakeProfileCount()) == NULL);
	CHECK(cudaNativeFakeProfileDefault() != NULL);
	/* No initialization has run, so there is no failure to report: the
	 * reason is "not attempted", which is not a success. */
	CHECK_EQ(cudaNativeInitFailureReason(), CUDA_NATIVE_INIT_NOT_ATTEMPTED);
	CHECK_EQ(cuCtxSynchronize(), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuDeviceGetCount(&count_devices), CUDA_ERROR_NOT_INITIALIZED);
	return (t_done("api native queries"));
}
