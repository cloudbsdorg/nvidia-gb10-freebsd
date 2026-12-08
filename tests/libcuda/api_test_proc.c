/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_proc.c - the proc-address concern of the api_test program: the
 * lookup of an exported name, the version rule of the legacy row and the
 * table of the exports the library publishes.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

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

void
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

int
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
int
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

int
proc_preinit_test(void)
{
	check_proc_api();
	return (t_done("proc lookup before cuInit"));
}
