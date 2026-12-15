/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The registration of memory a program already holds.  The driver has no
 * call that page-locks or maps memory it did not allocate, so the runtime
 * refuses the registration with its reason; a program that wants pinned
 * memory allocates it with cudaMallocHost.  A copy from memory that was
 * never registered works all the same, so a program that treats the refusal
 * as the loss of a speed-up goes on.
 */
#include <stddef.h>

#include "cudart_internal.h"

#define HOST_REGISTER_FLAGS_KNOWN					\
	((unsigned int)(cudaHostRegisterPortable | cudaHostRegisterMapped | \
	cudaHostRegisterIoMemory | cudaHostRegisterReadOnly))

cudaError_t
cudaHostRegister(void *ptr, size_t size, unsigned int flags)
{
	if (ptr == NULL || size == 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the region to register is empty"));
	if ((flags & ~HOST_REGISTER_FLAGS_KNOWN) != 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the registration flags are not ones the runtime knows"));
	return (cudart_fail(cudaErrorNotSupported,
	    "libcuda has no cuMemHostRegister: the driver cannot page-lock or "
	    "map memory it did not allocate; allocate the memory with "
	    "cudaMallocHost"));
}

cudaError_t
cudaHostUnregister(void *ptr)
{
	if (ptr == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the pointer to unregister is null"));
	/* Nothing is ever registered, so nothing is registered here. */
	return (cudart_fail(cudaErrorHostMemoryNotRegistered,
	    "the memory is not registered: the runtime registers none"));
}
