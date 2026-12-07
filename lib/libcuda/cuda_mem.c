/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The contexts the caller creates and the memory they hold.  The shared code
 * owns the CUDA contract: which call needs what, which pointer belongs to
 * which allocation and what a failure means.  The provider owns the memory:
 * the nvrm provider asks the resource manager for it, the fake provider
 * makes its own.
 *
 * This file holds the memory the library hands out: the device memory, the
 * host memory and the size of the memory of the device.  The concerns of
 * the memory API live in their own files; cuda_mem_internal.h names them.
 */
#include <stddef.h>

#include "cuda_internal.h"
#include "cuda_mem_internal.h"

static CUresult cuMemFree_body(CUdeviceptr dptr);
static CUresult cuMemFreeHost_body(void *p);

CUresult
cuMemAlloc(CUdeviceptr *dptr, size_t bytesize)
{
	struct CUctx_st *context;
	cuda_allocation *allocation;
	CUresult result;

	if (dptr == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (bytesize == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_allocate(context, 0, bytesize, &allocation);
	if (result != CUDA_SUCCESS)
		return (result);
	*dptr = allocation->device_ptr;
	return (CUDA_SUCCESS);
}

static CUresult
cuMemFree_body(CUdeviceptr dptr)
{
	struct CUctx_st *context;
	cuda_allocation *allocation;
	CUresult result;

	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	/* The lookup, the checks and the removal are one step: two threads
	 * that free one pointer get one success and one refusal. */
	allocation = cuda_registry_take_for(dptr, context, &result);
	if (allocation == NULL)
		return (result);
	cuda_registry_free_allocation(allocation);
	return (CUDA_SUCCESS);
}

CUresult
cuMemHostAlloc(void **pp, size_t bytesize, unsigned int flags)
{
	struct CUctx_st *context;
	cuda_allocation *allocation;
	CUresult result;

	if (pp == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	/* The memory handed out is ordinary system memory: it is neither
	 * write-combining nor cache-mapped, and it is not registered with
	 * the device. */
	if (flags != 0) {
		cuda_reason_set("the host memory is ordinary system memory: no "
		    "portable, device-mapped, write-combining or cache-mapped "
		    "host memory is implemented");
		return (CUDA_ERROR_NOT_SUPPORTED);
	}
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (bytesize == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_allocate(context, 1, bytesize, &allocation);
	if (result != CUDA_SUCCESS)
		return (result);
	*pp = allocation->host_address;
	return (CUDA_SUCCESS);
}

CUresult
cuMemAllocHost(void **pp, size_t bytesize)
{
	return (cuMemHostAlloc(pp, bytesize, 0));
}

static CUresult
cuMemFreeHost_body(void *p)
{
	struct CUctx_st *context;
	cuda_allocation *allocation;
	CUresult result;

	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	allocation = cuda_registry_take_host_for(p, context, &result);
	if (allocation == NULL)
		return (result);
	cuda_registry_free_allocation(allocation);
	return (CUDA_SUCCESS);
}

CUresult
cuMemGetInfo(size_t *free, size_t *total)
{
	struct CUctx_st *context;
	const cuda_mem_ops *ops;

	if (free == NULL || total == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	ops = cuda_mem_backend(context);
	if (ops == NULL || ops->info == NULL)
		return (cuda_mem_not_supported(CUDA_MEM_NO_BACKEND_REASON));
	return (ops->info(context->provider_context, free, total));
}

CUresult
cuMemFree(CUdeviceptr dptr)
{
	CUresult result;
	int old;

	old = cuda_mem_cancel_off();
	result = cuMemFree_body(dptr);
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuMemFreeHost(void *p)
{
	CUresult result;
	int old;

	old = cuda_mem_cancel_off();
	result = cuMemFreeHost_body(p);
	cuda_mem_cancel_restore(old);
	return (result);
}
