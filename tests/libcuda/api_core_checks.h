/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Error, procedure-address, context and native query checks.
 * Included by api_test.c to share its test state.
 */
#ifndef LIBCUDA_API_CORE_CHECKS_H_
#define LIBCUDA_API_CORE_CHECKS_H_

static void
check_error_api(void)
{
	static const CUresult errors[] = {
		CUDA_SUCCESS, CUDA_ERROR_INVALID_VALUE, CUDA_ERROR_OUT_OF_MEMORY,
		CUDA_ERROR_NOT_INITIALIZED, CUDA_ERROR_DEINITIALIZED,
		CUDA_ERROR_NO_DEVICE, CUDA_ERROR_INVALID_DEVICE,
		CUDA_ERROR_INVALID_CONTEXT, CUDA_ERROR_NOT_FOUND,
		CUDA_ERROR_NOT_SUPPORTED, CUDA_ERROR_UNKNOWN
	};
	static const char *const names[] = {
		"CUDA_SUCCESS", "CUDA_ERROR_INVALID_VALUE",
		"CUDA_ERROR_OUT_OF_MEMORY", "CUDA_ERROR_NOT_INITIALIZED",
		"CUDA_ERROR_DEINITIALIZED", "CUDA_ERROR_NO_DEVICE",
		"CUDA_ERROR_INVALID_DEVICE", "CUDA_ERROR_INVALID_CONTEXT",
		"CUDA_ERROR_NOT_FOUND", "CUDA_ERROR_NOT_SUPPORTED",
		"CUDA_ERROR_UNKNOWN"
	};
	const char *text;
	size_t i;

	for (i = 0; i < sizeof(errors) / sizeof(errors[0]); i++) {
		text = NULL;
		CHECK_EQ(cuGetErrorName(errors[i], &text), CUDA_SUCCESS);
		CHECK_STR(text, names[i]);
		text = NULL;
		CHECK_EQ(cuGetErrorString(errors[i], &text), CUDA_SUCCESS);
		CHECK(text != NULL && text[0] != '\0');
	}
	text = "unchanged";
	CHECK_EQ(cuGetErrorName((CUresult)123456, &text),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(text == NULL);
	text = "unchanged";
	CHECK_EQ(cuGetErrorString((CUresult)-9, &text),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(text == NULL);
	CHECK_EQ(cuGetErrorName(CUDA_SUCCESS, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGetErrorString(CUDA_SUCCESS, NULL), CUDA_ERROR_INVALID_VALUE);
}

static const char *const proc_names[] = {
#include "cuda_test_exports.inc"
};

static void
check_proc_name(const char *name)
{
	CUdriverProcAddressQueryResult status;
	void *expected, *actual;

	actual = NULL;
	status = CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND;
	CHECK_EQ(cuGetProcAddress(name, &actual, CUDA_VERSION, 0, &status),
	    CUDA_SUCCESS);
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SUCCESS);
	expected = dlsym(RTLD_DEFAULT, strcmp(name, "cuGetProcAddress") == 0 ?
	    "cuGetProcAddress_v2" : name);
	CHECK(expected != NULL);
	CHECK(actual == expected);
}

static void
check_proc_api(void)
{
	CUdriverProcAddressQueryResult status;
	typedef CUresult (*legacy_proc)(const char *, void **, int, cuuint64_t);
	legacy_proc legacy;
	void *pfn, *v2;
	size_t i;

	/* Time: O(exports * registry entries); Space: O(1). */
	for (i = 0; i < sizeof(proc_names) / sizeof(proc_names[0]); i++)
		check_proc_name(proc_names[i]);
	pfn = (void *)&status;
	CHECK_EQ(cuGetProcAddress("cuInit", &pfn, CUDA_VERSION,
	    CU_GET_PROC_ADDRESS_LEGACY_STREAM, &status), CUDA_SUCCESS);
	CHECK(pfn == dlsym(RTLD_DEFAULT, "cuInit"));
	CHECK_EQ(cuGetProcAddress("cuInit", &pfn, CUDA_VERSION,
	    CU_GET_PROC_ADDRESS_PER_THREAD_DEFAULT_STREAM, &status),
	    CUDA_SUCCESS);
	CHECK(pfn == dlsym(RTLD_DEFAULT, "cuInit"));

	pfn = (void *)&status;
	status = CU_GET_PROC_ADDRESS_SUCCESS;
	CHECK_EQ(cuGetProcAddress("cuNotARealEntryPoint", &pfn, CUDA_VERSION,
	    0, &status), CUDA_ERROR_NOT_FOUND);
	CHECK(pfn == NULL);
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND);
	pfn = (void *)&status;
	CHECK_EQ(cuGetProcAddress("", &pfn, CUDA_VERSION, 0, &status),
	    CUDA_ERROR_NOT_FOUND);
	CHECK(pfn == NULL);
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND);

	pfn = (void *)&status;
	CHECK_EQ(cuGetProcAddress("cuInit", &pfn, CUDA_VERSION + 10, 0,
	    &status), CUDA_ERROR_INVALID_VALUE);
	CHECK(pfn == NULL);
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_VERSION_NOT_SUFFICIENT);
	pfn = NULL;
	status = CU_GET_PROC_ADDRESS_VERSION_NOT_SUFFICIENT;
	CHECK_EQ(cuGetProcAddress("cuGetProcAddress", &pfn, 11020, 0,
	    &status), CUDA_SUCCESS);
	CHECK(pfn == dlsym(RTLD_DEFAULT, "cuGetProcAddress"));
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SUCCESS);
	/* The version rule of the legacy row has one boundary, and the two
	 * sides of it are different functions: below the introduction version
	 * the four-argument form, at and above it the five-argument one. */
	pfn = NULL;
	CHECK_EQ(cuGetProcAddress("cuGetProcAddress", &pfn, 11999, 0,
	    &status), CUDA_SUCCESS);
	CHECK(pfn == dlsym(RTLD_DEFAULT, "cuGetProcAddress"));
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SUCCESS);
	pfn = NULL;
	CHECK_EQ(cuGetProcAddress("cuGetProcAddress", &pfn, 12000, 0,
	    &status), CUDA_SUCCESS);
	CHECK(pfn == dlsym(RTLD_DEFAULT, "cuGetProcAddress_v2"));
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SUCCESS);
	CHECK_EQ(cuGetProcAddress("cuInit", &pfn, -1, 0, &status),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGetProcAddress("cuInit", &pfn, CUDA_VERSION, 4, &status),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGetProcAddress(NULL, &pfn, CUDA_VERSION, 0, &status),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGetProcAddress("cuInit", NULL, CUDA_VERSION, 0, &status),
	    CUDA_ERROR_INVALID_VALUE);
	pfn = NULL;
	CHECK_EQ(cuGetProcAddress("cuInit", &pfn, CUDA_VERSION, 0, NULL),
	    CUDA_SUCCESS);
	CHECK(pfn == dlsym(RTLD_DEFAULT, "cuInit"));

	v2 = dlsym(RTLD_DEFAULT, "cuGetProcAddress_v2");
	CHECK(v2 != NULL);
	if (v2 != NULL) {
		legacy = (legacy_proc)dlsym(RTLD_DEFAULT, "cuGetProcAddress");
		CHECK(legacy != NULL);
		if (legacy != NULL) {
			pfn = NULL;
			CHECK_EQ(legacy("cuInit", &pfn, CUDA_VERSION, 0),
			    CUDA_SUCCESS);
			CHECK(pfn == dlsym(RTLD_DEFAULT, "cuInit"));
			pfn = NULL;
			CHECK_EQ(legacy("cuGetProcAddress", &pfn, 11030, 0),
			    CUDA_SUCCESS);
			CHECK(pfn == (void *)legacy);
			pfn = NULL;
			CHECK_EQ(legacy("cuGetProcAddress", &pfn, 11999, 0),
			    CUDA_SUCCESS);
			CHECK(pfn == (void *)legacy);
			pfn = NULL;
			CHECK_EQ(legacy("cuGetProcAddress", &pfn, 12000, 0),
			    CUDA_SUCCESS);
			CHECK(pfn == v2);
		}
	}
}

static int
proc_from_stdin_test(void)
{
	char name[256];
	size_t length;
	unsigned count = 0;

	/* Time: O(input bytes * registry entries); Space: O(name length). */
	while (fgets(name, sizeof(name), stdin) != NULL) {
		length = strlen(name);
		if (length != 0 && name[length - 1] == '\n')
			name[--length] = '\0';
		CHECK(length != 0 && length + 1 < sizeof(name));
		check_proc_name(name);
		count++;
	}
	CHECK(!ferror(stdin));
	CHECK_EQ(count, sizeof(proc_names) / sizeof(proc_names[0]));
	return (t_done("proc exports match the dynamic ABI"));
}

/* The version rule of the legacy proc-address row: below the introduction
 * version the four-argument form, at and above it the five-argument one.
 * The test does not read the addresses from the dynamic symbol table: it
 * compares what the library returns with the address of the function the
 * header declares, so the check works in a binary that links the library
 * sources directly. */
static int
proc_version_test(void)
{
	CUdriverProcAddressQueryResult status;
	void *below = NULL, *at = NULL, *v2 = NULL;

	status = CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND;
	CHECK_EQ(cuGetProcAddress("cuGetProcAddress", &below, 11999, 0, &status),
	    CUDA_SUCCESS);
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SUCCESS);
	CHECK(below != NULL);
	status = CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND;
	CHECK_EQ(cuGetProcAddress("cuGetProcAddress", &at, 12000, 0, &status),
	    CUDA_SUCCESS);
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SUCCESS);
	CHECK(at != NULL);
	/* The five-argument form is the one the table holds at that version. */
	status = CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND;
	CHECK_EQ(cuGetProcAddress("cuGetProcAddress_v2", &v2, CUDA_VERSION, 0,
	    &status), CUDA_SUCCESS);
	CHECK_EQ(status, CU_GET_PROC_ADDRESS_SUCCESS);
	CHECK(at == v2);
	/* Below the introduction version another function is returned: the
	 * four-argument form. */
	CHECK(below != at);
	return (t_done("api proc-address version boundary"));
}

static int
proc_preinit_test(void)
{
	check_proc_api();
	return (t_done("proc lookup before cuInit"));
}

static void
check_context_basics(CUdevice dev)
{
	CUcontext first = NULL, second = NULL, current = (CUcontext)&current;
	CUdevice from_ctx = -1;

	CHECK_EQ(cuDevicePrimaryCtxRetain(NULL, dev), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&first, 88),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDevicePrimaryCtxRelease(88), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&first, dev), CUDA_SUCCESS);
	CHECK(first != NULL);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&second, dev), CUDA_SUCCESS);
	CHECK(second == first);
	CHECK_EQ(cuCtxGetCurrent(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == NULL);
	CHECK_EQ(cuCtxGetDevice(&from_ctx), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent((CUcontext)(uintptr_t)1),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == first);
	CHECK_EQ(cuCtxGetDevice(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetDevice(&from_ctx), CUDA_SUCCESS);
	CHECK_EQ(from_ctx, dev);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetDevice(&from_ctx), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == NULL);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&second, dev), CUDA_SUCCESS);
	CHECK(second == first);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_SUCCESS);
}

/* The native queries answer from the library's tables and do not start the
 * initialization: a device query after them still reports that the library is
 * not initialized. */
static int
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

#endif
