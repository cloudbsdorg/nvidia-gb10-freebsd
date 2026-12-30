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
#include <stdint.h>
#include <stdlib.h>

#include "cuda_internal.h"
#include "cuda_mem_internal.h"
#include "cuda_kernel_internal.h"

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

/* Driver API row elements are words, double words or 16-byte vectors. */
enum { PITCH_WORD = 4, PITCH_DOUBLE_WORD = 8, PITCH_VECTOR = 16 };

CUresult
cuMemAllocPitch(CUdeviceptr *dptr, size_t *pPitch, size_t WidthInBytes,
    size_t Height, unsigned int ElementSizeBytes)
{
	size_t alignment, pitch;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	if (dptr == NULL || pPitch == NULL || WidthInBytes == 0 || Height == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	if (ElementSizeBytes != PITCH_WORD && ElementSizeBytes != PITCH_DOUBLE_WORD &&
	    ElementSizeBytes != PITCH_VECTOR)
		return (CUDA_ERROR_INVALID_VALUE);
	/* Start every row on a full warp of the requested element width. */
	alignment = CUDA_WARP_SIZE * ElementSizeBytes;
	if (WidthInBytes > SIZE_MAX - (alignment - 1))
		return (CUDA_ERROR_INVALID_VALUE);
	pitch = (WidthInBytes + alignment - 1) & ~(alignment - 1);
	if (Height > SIZE_MAX / pitch)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuMemAlloc(dptr, pitch * Height);
	if (result == CUDA_SUCCESS)
		*pPitch = pitch;
	return (result);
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

/*
 * The flags of cuMemHostAlloc are the three of the public documentation, in
 * any combination, and every other bit is CUDA_ERROR_INVALID_VALUE.  Both
 * providers give a host allocation a device address and keep it pinned, so
 * DEVICEMAP and PORTABLE are what they say: the device address
 * cuMemHostGetDevicePointer answers, and an allocation that every context
 * may use, name, query and free.  WRITECOMBINED is the one this library does
 * not do: the memory is ordinary cached memory, which behaves the same for
 * every read and write and is only slower to write to the bus than
 * write-combined memory would be (libcuda(3) says so).  The flags are kept,
 * and cuMemHostGetFlags reports what was asked.
 */
#define HOSTALLOC_FLAGS	(CU_MEMHOSTALLOC_PORTABLE | CU_MEMHOSTALLOC_DEVICEMAP | \
	CU_MEMHOSTALLOC_WRITECOMBINED)

CUresult
cuMemHostAlloc(void **pp, size_t bytesize, unsigned int flags)
{
	struct CUctx_st *context;
	cuda_allocation *allocation;
	CUresult result;

	if (pp == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if ((flags & ~HOSTALLOC_FLAGS) != 0) {
		cuda_reason_set("host allocation flags: only "
		    "CU_MEMHOSTALLOC_PORTABLE, _DEVICEMAP and _WRITECOMBINED "
		    "exist");
		return (CUDA_ERROR_INVALID_VALUE);
	}
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (bytesize == 0)
		return (CUDA_ERROR_INVALID_VALUE);
	result = cuda_registry_allocate(context, 1, bytesize, &allocation);
	if (result != CUDA_SUCCESS)
		return (result);
	/* the memory is not known to the caller yet: no lock is needed */
	allocation->host_flags = flags;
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

/* The flags of cuMemHostRegister this library takes: the copies of this
 * library are made by the CPU, so memory that every context may use
 * (portable) and memory the device only reads (read only) are what any
 * registered memory already is. */
#define HOST_REGISTER_FLAGS_SUPPORTED ((unsigned)(CU_MEMHOSTREGISTER_PORTABLE | \
    CU_MEMHOSTREGISTER_READ_ONLY))
#define HOST_REGISTER_FLAGS_KNOWN ((unsigned)(HOST_REGISTER_FLAGS_SUPPORTED | \
    CU_MEMHOSTREGISTER_DEVICEMAP | CU_MEMHOSTREGISTER_IOMEMORY))

CUresult
cuMemHostRegister(void *p, size_t bytesize, unsigned int Flags)
{
	struct CUctx_st *context;
	cuda_allocation *entry;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if (p == NULL || bytesize == 0 || (uintptr_t)p + bytesize < (uintptr_t)p)
		return (cuda_mem_refuse(CUDA_ERROR_INVALID_VALUE, "the memory "
		    "to register is null, empty or runs past the address space"));
	if ((Flags & ~HOST_REGISTER_FLAGS_KNOWN) != 0)
		return (cuda_mem_refuse(CUDA_ERROR_INVALID_VALUE, "the "
		    "registration flags are not ones the Driver API knows"));
	if ((Flags & ~HOST_REGISTER_FLAGS_SUPPORTED) != 0)
		return (cuda_mem_not_supported("the registered memory is "
		    "reached by the CPU and is not mapped for the device: "
		    "CU_MEMHOSTREGISTER_DEVICEMAP and "
		    "CU_MEMHOSTREGISTER_IOMEMORY are not implemented"));
	entry = calloc(1, sizeof(*entry));
	if (entry == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	entry->host = 1;
	entry->registered = 1;
	entry->host_address = p;
	entry->bytes = bytesize;
	entry->context = context;
	result = cuda_registry_insert_registered(entry);
	if (result != CUDA_SUCCESS) {
		free(entry);
		return (cuda_mem_refuse(result, "part of the memory is "
		    "registered or made by cuMemHostAlloc already"));
	}
	return (CUDA_SUCCESS);
}

CUresult
cuMemHostUnregister(void *p)
{
	struct CUctx_st *context;
	cuda_allocation *entry;
	CUresult result = cuda_registry_result();
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	old = cuda_mem_cancel_off();
	entry = cuda_registry_take_registered(p, context, &result);
	if (entry != NULL)
		cuda_registry_free_allocation(entry);
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuMemGetAddressRange(CUdeviceptr *pbase, size_t *psize, CUdeviceptr dptr)
{
	struct CUctx_st *context;
	cuda_allocation *allocation;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	allocation = cuda_registry_acquire_at(dptr, context, &result);
	if (allocation == NULL)
		return (result);
	if (allocation->host || allocation->module_owned ||
	    allocation->vmm != NULL)
		result = CUDA_ERROR_INVALID_VALUE;
	else {
		if (pbase != NULL)
			*pbase = allocation->device_ptr;
		if (psize != NULL)
			*psize = allocation->bytes;
	}
	cuda_registry_release(allocation);
	return (result);
}

/* Query one live byte while holding the host allocation. Registration
 * alone creates neither a host allocation nor a device alias. */
static CUresult
host_allocation_info(void *p, CUdeviceptr *alias, unsigned int *flags)
{
	struct CUctx_st *context;
	cuda_allocation *allocation;
	CUresult result = cuda_registry_result();

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	if ((alias == NULL && flags == NULL) || p == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	allocation = cuda_registry_acquire_host(p, 1);
	if (allocation == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (allocation->context != context &&
	    (allocation->host_flags & CU_MEMHOSTALLOC_PORTABLE) == 0)
		result = CUDA_ERROR_INVALID_CONTEXT;
	else if (allocation->registered)
		result = CUDA_ERROR_INVALID_VALUE;
	else if (alias != NULL && (allocation->host_flags &
	    CU_MEMHOSTALLOC_DEVICEMAP) == 0) {
		/* "cuMemHostGetDevicePointer() will fail if the
		 * CU_MEMALLOCHOST_DEVICEMAP flag was not specified at the time
		 * the memory was allocated" (CUDA Driver API, Memory
		 * Management) */
		cuda_reason_set("the memory was made without "
		    "CU_MEMHOSTALLOC_DEVICEMAP: it has no device pointer");
		result = CUDA_ERROR_INVALID_VALUE;
	} else if (alias != NULL && allocation->context != context) {
		cuda_reason_set("the device address of portable pinned memory "
		    "is the one of the context that made it");
		result = CUDA_ERROR_NOT_SUPPORTED;
	} else if (alias != NULL)
		*alias = allocation->device_ptr +
		    ((uintptr_t)p - (uintptr_t)allocation->host_address);
	else
		*flags = allocation->host_flags;
	cuda_registry_release(allocation);
	return (result);
}

CUresult
cuMemHostGetFlags(unsigned int *pFlags, void *p)
{
	return (host_allocation_info(p, NULL, pFlags));
}

CUresult
cuMemHostGetDevicePointer(CUdeviceptr *pdptr, void *p, unsigned int Flags)
{
	return (host_allocation_info(p, Flags == 0 ? pdptr : NULL, NULL));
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

/* The contract of the frees (cuMemFree, cuMemFreeHost), two rules:
 *   CUDA_SUCCESS  the memory was released for the caller.  A provider whose
 *                 unmap for the GPU was refused keeps the object on its
 *                 pending list and the call still succeeds: the caller has
 *                 nothing to retry.
 *   an error      nothing was released.  A pointer the library made is
 *                 still its caller's and can be freed again; a pointer it
 *                 never made (an address in the middle of an allocation, a
 *                 foreign one) was never the caller's to free.
 * Every check that can refuse (no current context, an unknown address, a
 * sticky error of the context, say) stands before the release.  The runtime
 * (cudaFree, cudaFreeHost) relies on it: it puts the record of the memory it
 * took out back on an error. */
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

/* The contract of cuMemFree holds for this call too. */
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
