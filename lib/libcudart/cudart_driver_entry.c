/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Runtime access to the Driver API's versioned function addresses.
 */
#include "cudart_internal.h"

cudaError_t
cudaGetDriverEntryPoint(const char *symbol, void **funcPtr,
    unsigned long long flags, cudaDriverEntryPointQueryResult *driverStatus)
{
	CUdriverProcAddressQueryResult query = CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND;
	cuuint64_t driver_flags;
	cudaError_t ready;
	CUresult result;
	void *address = NULL;

	if (funcPtr == NULL || symbol == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the driver symbol name or function output pointer is null"));
	*funcPtr = NULL;
	if (driverStatus != NULL)
		*driverStatus = cudaDriverEntryPointSymbolNotFound;

	switch (flags) {
	case cudaEnableDefault:
		driver_flags = CU_GET_PROC_ADDRESS_DEFAULT;
		break;
	case cudaEnableLegacyStream:
		driver_flags = CU_GET_PROC_ADDRESS_LEGACY_STREAM;
		break;
	case cudaEnablePerThreadDefaultStream:
		driver_flags = CU_GET_PROC_ADDRESS_PER_THREAD_DEFAULT_STREAM;
		break;
	default:
		return (cudart_fail(cudaErrorInvalidValue,
		    "the driver entry point search mode is invalid"));
	}

	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	if (cudart_driver_api.cuGetProcAddress_v2 == NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "the driver does not provide versioned entry point lookup"));

	result = cudart_driver_api.cuGetProcAddress_v2(symbol, &address,
	    CUDART_VERSION, driver_flags, &query);
	if (result != CUDA_SUCCESS && result != CUDA_ERROR_NOT_FOUND &&
	    !(result == CUDA_ERROR_INVALID_VALUE &&
	    query == CU_GET_PROC_ADDRESS_VERSION_NOT_SUFFICIENT))
		return (cudart_driver_fail(result,
		    "the driver could not look up its entry point"));

	if (result == CUDA_SUCCESS && address != NULL) {
		*funcPtr = address;
		if (driverStatus != NULL)
			*driverStatus = cudaDriverEntryPointSuccess;
	} else if (query == CU_GET_PROC_ADDRESS_VERSION_NOT_SUFFICIENT &&
	    driverStatus != NULL) {
		*driverStatus = cudaDriverEntryPointVersionNotSufficent;
	}
	return (cudaSuccess);
}
