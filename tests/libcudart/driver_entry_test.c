/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Runtime lookup of native Driver API entry points.
 */
#include <limits.h>

#include <cuda_runtime_api.h>
#include "cudart_driver.h"
#include "stream_waiter.h"

static CUresult fixture_result;
static CUdriverProcAddressQueryResult fixture_query;

static CUresult
lookup_fixture(const char *symbol, void **address, int version,
    cuuint64_t flags, CUdriverProcAddressQueryResult *query)
{
	CHECK_STR(symbol, "cuDriverGetVersion");
	CHECK_EQ(version, CUDART_VERSION);
	CHECK_EQ(flags, CU_GET_PROC_ADDRESS_LEGACY_STREAM);
	*query = fixture_query;
	*address = NULL;
	return (fixture_result);
}

static void
check_driver_lookup_errors(void)
{
	__typeof__(cuGetProcAddress_v2) *saved =
	    cudart_driver_api.cuGetProcAddress_v2;
	cudaDriverEntryPointQueryResult query = cudaDriverEntryPointSuccess;
	void *address = BOGUS_HANDLE;
	int version;

	cudart_driver_api.cuGetProcAddress_v2 = NULL;
	FAILS(cudaGetDriverEntryPoint("cuDriverGetVersion", &address,
	    cudaEnableDefault, &query), cudaErrorNotSupported);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointSymbolNotFound);
	CHECK_EQ(cudaDriverGetVersion(&version), cudaSuccess);

	cudart_driver_api.cuGetProcAddress_v2 = lookup_fixture;
	fixture_result = CUDA_ERROR_INVALID_VALUE;
	fixture_query = CU_GET_PROC_ADDRESS_VERSION_NOT_SUFFICIENT;
	address = BOGUS_HANDLE;
	CHECK_EQ(cudaGetDriverEntryPoint("cuDriverGetVersion", &address,
	    cudaEnableLegacyStream, &query), cudaSuccess);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointVersionNotSufficent);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);

	fixture_result = CUDA_ERROR_INVALID_VALUE;
	fixture_query = CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND;
	FAILS(cudaGetDriverEntryPoint("cuDriverGetVersion", &address,
	    cudaEnableLegacyStream, &query), cudaErrorInvalidValue);
	CHECK(address == NULL);

	cudart_driver_api.cuGetProcAddress_v2 = saved;
}

static void
check_explicit_driver_version(void)
{
	enum { LEGACY_LOOKUP_CUDA_VERSION = 11080 };
	cudaDriverEntryPointQueryResult query = cudaDriverEntryPointSymbolNotFound;
	void *address = BOGUS_HANDLE;
	void *native_address = NULL;
	__typeof__(cuGetProcAddress_v2) *saved =
	    cudart_driver_api.cuGetProcAddress_v2;

	FAILS(cudaGetDriverEntryPointByVersion(NULL, &address, CUDART_VERSION,
	    cudaEnableDefault, &query), cudaErrorInvalidValue);
	FAILS(cudaGetDriverEntryPointByVersion("cuDriverGetVersion", NULL,
	    CUDART_VERSION, cudaEnableDefault, &query), cudaErrorInvalidValue);
	FAILS(cudaGetDriverEntryPointByVersion("cuDriverGetVersion", &address,
	    CUDART_VERSION, UNKNOWN_FLAG, &query), cudaErrorInvalidValue);
	CHECK(address == NULL);

	CHECK_EQ(cuGetProcAddress_v2("cuGetProcAddress", &native_address,
	    LEGACY_LOOKUP_CUDA_VERSION, CU_GET_PROC_ADDRESS_LEGACY_STREAM,
	    NULL), CUDA_SUCCESS);
	CHECK_EQ(cudaGetDriverEntryPointByVersion("cuGetProcAddress", &address,
	    LEGACY_LOOKUP_CUDA_VERSION, cudaEnableLegacyStream, &query),
	    cudaSuccess);
	CHECK_EQ(query, cudaDriverEntryPointSuccess);
	CHECK(address != NULL && address == native_address);
	CHECK(address != (void *)&cuGetProcAddress_v2);

	CHECK_EQ(cudaGetDriverEntryPointByVersion("cuGetProcAddress", &address,
	    CUDART_VERSION, cudaEnablePerThreadDefaultStream, NULL),
	    cudaSuccess);
	CHECK(address == (void *)&cuGetProcAddress_v2);

	CHECK_EQ(cudaGetDriverEntryPointByVersion("cuDriverGetVersion",
	    &address, CUDART_VERSION + 1, cudaEnableDefault, &query),
	    cudaSuccess);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointVersionNotSufficent);
	address = BOGUS_HANDLE;
	CHECK_EQ(cudaGetDriverEntryPointByVersion("cuDriverGetVersion",
	    &address, UINT_MAX, cudaEnableDefault, &query), cudaSuccess);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointVersionNotSufficent);

	CHECK_EQ(cudaGetDriverEntryPointByVersion("cuNoSuchNativeSymbol",
	    &address, CUDART_VERSION, cudaEnableDefault, &query), cudaSuccess);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointSymbolNotFound);

	cudart_driver_api.cuGetProcAddress_v2 = NULL;
	FAILS(cudaGetDriverEntryPointByVersion("cuDriverGetVersion", &address,
	    CUDART_VERSION, cudaEnableDefault, &query), cudaErrorNotSupported);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointSymbolNotFound);
	cudart_driver_api.cuGetProcAddress_v2 = saved;
}

static int
entry_mode(int argc, char **argv)
{
	cudaDriverEntryPointQueryResult query = cudaDriverEntryPointSymbolNotFound;
	CUresult (*driver_get_version)(int *);
	int runtime_version = 0, driver_version = 0, count = -1;
	void *address = NULL;

	(void)argc;
	(void)argv;

	FAILS(cudaGetDriverEntryPoint(NULL, &address, cudaEnableDefault, &query),
	    cudaErrorInvalidValue);
	FAILS(cudaGetDriverEntryPoint("cuDriverGetVersion", NULL,
	    cudaEnableDefault, &query), cudaErrorInvalidValue);
	FAILS(cudaGetDriverEntryPoint("cuDriverGetVersion", &address,
	    UNKNOWN_FLAG, &query), cudaErrorInvalidValue);
	FAILS(cudaGetDriverEntryPoint("cuDriverGetVersion", &address,
	    cudaEnableLegacyStream | cudaEnablePerThreadDefaultStream, &query),
	    cudaErrorInvalidValue);

	CHECK_EQ(cudaGetDriverEntryPoint("cuDriverGetVersion", &address,
	    cudaEnableDefault, &query), cudaSuccess);
	CHECK_EQ(query, cudaDriverEntryPointSuccess);
	CHECK(address != NULL);
	if (address != NULL) {
		driver_get_version = (CUresult (*)(int *))address;
		CHECK_EQ(driver_get_version(&driver_version), CUDA_SUCCESS);
		CHECK_EQ(cudaDriverGetVersion(&runtime_version), cudaSuccess);
		CHECK_EQ(driver_version, runtime_version);
	}

	/* PTDS lookup falls back to the ordinary symbol when it has no variant. */
	CHECK_EQ(cudaGetDriverEntryPoint("cuDriverGetVersion", &address,
	    cudaEnablePerThreadDefaultStream, NULL), cudaSuccess);
	CHECK(address != NULL);

	/* Starting with a present address checks that a miss clears the output. */
	CHECK_EQ(cudaGetDriverEntryPoint("cuNoSuchNativeSymbol", &address,
	    cudaEnableLegacyStream, &query), cudaSuccess);
	CHECK_EQ(query, cudaDriverEntryPointSymbolNotFound);
	CHECK(address == NULL);
	/* With no status to read the miss from, it is an error. */
	CHECK_EQ(cudaGetDriverEntryPoint("cuNoSuchNativeSymbol", &address,
	    cudaEnableDefault, NULL), cudaErrorSymbolNotFound);
	CHECK(address == NULL);
	CHECK_EQ(cudaGetLastError(), cudaErrorSymbolNotFound);
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	CHECK_EQ(cudaGetDriverEntryPointByVersion("cuDriverGetVersion", &address,
	    CUDART_VERSION + 1, cudaEnableDefault, NULL), cudaErrorSymbolNotFound);
	CHECK(address == NULL);
	CHECK_EQ(cudaGetLastError(), cudaErrorSymbolNotFound);
	CHECK_EQ(cudaGetDeviceCount(&count), cudaSuccess);
	CHECK_EQ(count, 0);
	check_driver_lookup_errors();
	check_explicit_driver_version();
	return (t_done("driver entry point"));
}

static int
driver_down_mode(int argc, char **argv)
{
	cudaDriverEntryPointQueryResult query = cudaDriverEntryPointSuccess;
	void *address = BOGUS_HANDLE;

	(void)argc;
	(void)argv;
	FAILS(cudaGetDriverEntryPoint("cuDriverGetVersion", &address,
	    cudaEnableDefault, &query), cudaErrorNotSupported);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointSymbolNotFound);
	address = BOGUS_HANDLE;
	query = cudaDriverEntryPointSuccess;
	FAILS(cudaGetDriverEntryPointByVersion("cuDriverGetVersion", &address,
	    CUDART_VERSION, cudaEnableDefault, &query), cudaErrorNotSupported);
	CHECK(address == NULL);
	CHECK_EQ(query, cudaDriverEntryPointSymbolNotFound);
	return (t_done("driver entry point without a provider"));
}

int
main(int argc, char **argv)
{
	static const struct test_mode modes[] = {
		{ "entry", entry_mode }, { "driver-down", driver_down_mode },
	};

	return (modes_main(argc, argv, modes, sizeof(modes) / sizeof(modes[0]),
	    "driver_entry_test entry|driver-down"));
}
