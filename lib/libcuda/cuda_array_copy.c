/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Byte-offset transfers between ordinary one-dimensional arrays,
 * linear device allocations and host buffers.
 */
#include <stdlib.h>

#include "cuda_array_internal.h"
#include "cuda_sync_internal.h"

struct endpoint {
	CUmemorytype type;
	CUarray array;
	size_t offset;
	CUdeviceptr device;
	void *host;
};

static CUresult
check_endpoint(const struct endpoint *end, CUcontext context, size_t bytes)
{
	CUarray array;
	CUresult result;
	size_t element;

	if (end->type == CU_MEMORYTYPE_HOST)
		return (end->host == NULL ? CUDA_ERROR_INVALID_VALUE : CUDA_SUCCESS);
	if (end->type == CU_MEMORYTYPE_DEVICE)
		return (end->device == 0 ? CUDA_ERROR_INVALID_VALUE : CUDA_SUCCESS);
	result = cuda_array_lookup_locked(end->array, context, &array);
	if (result != CUDA_SUCCESS)
		return (result);
	if (array->desc.Height != 0 || end->offset > array->bytes ||
	    bytes > array->bytes - end->offset)
		return (CUDA_ERROR_INVALID_VALUE);
	element = array->bytes / array->desc.Width;
	if (end->offset % element != 0 || bytes % element != 0)
		return (CUDA_ERROR_INVALID_VALUE);
	return (CUDA_SUCCESS);
}

/* One endpoint is always an array. The lock keeps its backing object
 * live. Linear device addresses use the existing range and VMM checks. */
static CUresult
stage(const struct endpoint *dst, const struct endpoint *src, size_t bytes)
{
	CUarray from = src->array, to = dst->array;
	void *buffer;
	CUresult result;

	if (src->type == CU_MEMORYTYPE_HOST)
		return (to->ops->write(to->object, dst->offset, src->host, bytes));
	if (dst->type == CU_MEMORYTYPE_HOST)
		return (from->ops->read(from->object, src->offset, dst->host, bytes));
	buffer = malloc(bytes);
	if (buffer == NULL)
		return (CUDA_ERROR_OUT_OF_MEMORY);
	if (from != NULL)
		result = from->ops->read(from->object, src->offset, buffer, bytes);
	else
		result = cuMemcpyDtoH(buffer, src->device, bytes);
	if (result == CUDA_SUCCESS) {
		if (to != NULL)
			result = to->ops->write(to->object, dst->offset, buffer, bytes);
		else
			result = cuMemcpyHtoD(dst->device, buffer, bytes);
	}
	free(buffer);
	return (result);
}

static CUresult
transfer_locked(const struct endpoint *dst, const struct endpoint *src,
    size_t bytes, CUcontext context)
{
	cuda_allocation *host = NULL;
	void *address = src->host != NULL ? src->host : dst->host;
	CUresult result = check_endpoint(src, context, bytes);

	if (result == CUDA_SUCCESS)
		result = check_endpoint(dst, context, bytes);
	if (result != CUDA_SUCCESS || bytes == 0)
		return (result);
	if (src->array != NULL && dst->array != NULL &&
	    src->array->bytes / src->array->desc.Width !=
	    dst->array->bytes / dst->array->desc.Width)
		return (CUDA_ERROR_INVALID_VALUE);
	if (address != NULL)
		host = cuda_registry_acquire_host(address, 1);
	if (host != NULL && bytes > host->bytes -
	    ((uintptr_t)address - (uintptr_t)host->host_address))
		result = CUDA_ERROR_INVALID_VALUE;
	else
		result = stage(dst, src, bytes);
	if (host != NULL)
		cuda_registry_release(host);
	return (result);
}

static CUresult
transfer(struct endpoint dst, struct endpoint src, size_t bytes)
{
	CUcontext context;
	struct CUstream_st *held = NULL;
	CUresult result = cuda_registry_result();
	int old;

	if (result != CUDA_SUCCESS)
		return (result);
	context = cuda_current_context();
	if (context == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	old = cuda_mem_cancel_off();
	result = cuda_stream_run_begin(NULL, context, &held);
	if (result == CUDA_SUCCESS) {
		pthread_mutex_lock(&cuda_array_lock);
		result = transfer_locked(&dst, &src, bytes, context);
		pthread_mutex_unlock(&cuda_array_lock);
		cuda_stream_release(held);
	}
	cuda_mem_cancel_restore(old);
	return (result);
}

static struct endpoint
array_at(CUarray array, size_t offset)
{
	return ((struct endpoint){
		.type = CU_MEMORYTYPE_ARRAY, .array = array, .offset = offset
	});
}

CUresult
cuMemcpyHtoA(CUarray dst, size_t offset, const void *src, size_t bytes)
{
	struct endpoint host = {
		.type = CU_MEMORYTYPE_HOST, .host = (void *)(uintptr_t)src
	};

	return (transfer(array_at(dst, offset), host, bytes));
}

CUresult
cuMemcpyAtoH(void *dst, CUarray src, size_t offset, size_t bytes)
{
	struct endpoint host = { .type = CU_MEMORYTYPE_HOST, .host = dst };

	return (transfer(host, array_at(src, offset), bytes));
}

CUresult
cuMemcpyDtoA(CUarray dst, size_t offset, CUdeviceptr src, size_t bytes)
{
	struct endpoint device = { .type = CU_MEMORYTYPE_DEVICE, .device = src };

	return (transfer(array_at(dst, offset), device, bytes));
}

CUresult
cuMemcpyAtoD(CUdeviceptr dst, CUarray src, size_t offset, size_t bytes)
{
	struct endpoint device = { .type = CU_MEMORYTYPE_DEVICE, .device = dst };

	return (transfer(device, array_at(src, offset), bytes));
}

CUresult
cuMemcpyAtoA(CUarray dst, size_t dstOffset, CUarray src, size_t srcOffset,
    size_t bytes)
{
	return (transfer(array_at(dst, dstOffset), array_at(src, srcOffset), bytes));
}
