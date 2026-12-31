/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registration of memory a program already holds.  The driver keeps the
 * list of the ranges (cuMemHostRegister): the copies of this library are made
 * by the CPU, so registered memory is not page-locked or mapped, and the
 * flags that ask for a mapping (cudaHostRegisterMapped and
 * cudaHostRegisterIoMemory) are refused with the reason of the driver.
 */
#include <stddef.h>
#include <stdint.h>

#include "cudart_internal.h"

#define HOST_REGISTER_FLAGS_KNOWN					\
	((unsigned int)(cudaHostRegisterPortable | cudaHostRegisterMapped | \
	cudaHostRegisterIoMemory | cudaHostRegisterReadOnly))

cudaError_t
cudaHostRegister(void *ptr, size_t size, unsigned int flags)
{
	cudaError_t status;
	CUresult result;
	int device = 0;

	if (ptr == NULL || size == 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the region to register is empty"));
	if ((flags & ~HOST_REGISTER_FLAGS_KNOWN) != 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the registration flags are not ones the runtime knows"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(&device);
	if (status != cudaSuccess)
		return (status);
	result = cuMemHostRegister(ptr, size, flags);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not "
		    "register the memory"));
	return (cudaSuccess);
}

cudaError_t
cudaHostUnregister(void *ptr)
{
	cudaError_t status;
	CUresult result;
	int device = 0;

	if (ptr == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the pointer to unregister is null"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(&device);
	if (status != cudaSuccess)
		return (status);
	result = cuMemHostUnregister(ptr);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver would not "
		    "unregister the memory"));
	return (cudaSuccess);
}

cudaError_t
cudaHostGetFlags(unsigned int *pFlags, void *pHost)
{
	cudaError_t status;
	CUresult result;

	if (pFlags == NULL || pHost == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the flags query wants both pointers"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	if (cudart_driver_api.cuMemHostGetFlags == NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "the driver does not provide the flags of pinned host "
		    "memory"));
	status = cudart_context_ensure(NULL);
	if (status != cudaSuccess)
		return (status);
	result = cudart_driver_api.cuMemHostGetFlags(pFlags, pHost);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result, "the driver could not "
		    "report the flags of the pinned host memory"));
	return (cudaSuccess);
}

cudaError_t
cudaHostGetDevicePointer(void **pDevice, void *pHost, unsigned int flags)
{
	const unsigned int no_flags = 0;
	cudaError_t status;
	CUdeviceptr address;
	CUresult result;

	if (pDevice == NULL || pHost == NULL || flags != no_flags)
		return (cudart_fail(cudaErrorInvalidValue,
		    "host alias lookup requires both pointers and zero flags"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	if (cudart_driver_api.cuMemHostGetDevicePointer == NULL)
		return (cudart_fail(cudaErrorNotSupported,
		    "the driver does not provide pinned host alias lookup"));
	status = cudart_context_ensure(NULL);
	if (status != cudaSuccess)
		return (status);
	result = cudart_driver_api.cuMemHostGetDevicePointer(&address, pHost,
	    flags);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver could not translate the pinned host pointer"));
	*pDevice = (void *)(uintptr_t)address;
	return (cudaSuccess);
}
