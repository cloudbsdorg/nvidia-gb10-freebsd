/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The memory of the runtime.  The device memory of a program is allocated by
 * the driver; the runtime forwards each call to the driver call of the same
 * meaning and keeps one thing of its own: the list of the allocations
 * it made.  The list answers two questions the driver call does not ask: which
 * side of a copy is the device (cudaMemcpyDefault names no side), and whether
 * a copy kind agrees with the pointers it was given.  The driver still checks
 * every address and every range itself.
 *
 * A copy between two host addresses is made by the runtime itself.  Streams
 * are not implemented: the driver runs a launch and a copy to its end before
 * it returns, so the asynchronous calls refuse every stream but the default
 * one and then behave as their synchronous twins.
 */
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cudart_internal.h"

/* One allocation of the runtime. */
struct allocation {
	uintptr_t base;
	size_t size;
	int device;
	enum cudaMemoryType type;
};

static struct allocation *allocations;
static size_t allocation_count;
static size_t allocation_capacity;
static pthread_mutex_t allocation_lock = PTHREAD_MUTEX_INITIALIZER;

/* Record an allocation.  Time: O(1) amortized; Space: O(allocations). */
static int
allocation_add(uintptr_t base, size_t size, int device,
    enum cudaMemoryType type)
{
	pthread_mutex_lock(&allocation_lock);
	if (allocation_count == allocation_capacity) {
		size_t capacity = allocation_capacity == 0 ? 16 :
		    allocation_capacity * 2;
		struct allocation *grown = realloc(allocations,
		    capacity * sizeof(*grown));

		if (grown == NULL) {
			pthread_mutex_unlock(&allocation_lock);
			return (-1);
		}
		allocations = grown;
		allocation_capacity = capacity;
	}
	allocations[allocation_count].base = base;
	allocations[allocation_count].size = size;
	allocations[allocation_count].device = device;
	allocations[allocation_count].type = type;
	allocation_count++;
	pthread_mutex_unlock(&allocation_lock);
	return (0);
}

/* Forget the allocation that starts at base.  Time: O(allocations). */
static void
allocation_remove(uintptr_t base)
{
	size_t i;

	pthread_mutex_lock(&allocation_lock);
	for (i = 0; i < allocation_count; i++)
		if (allocations[i].base == base) {
			allocations[i] = allocations[--allocation_count];
			break;
		}
	pthread_mutex_unlock(&allocation_lock);
}

/* Look up an address inside an allocation of the runtime.
 * Time: O(allocations); Space: O(1). */
static int
allocation_find(const void *pointer, struct allocation *out)
{
	uintptr_t address = (uintptr_t)pointer;
	size_t i;
	int found = 0;

	pthread_mutex_lock(&allocation_lock);
	for (i = 0; i < allocation_count; i++)
		if (address >= allocations[i].base &&
		    address - allocations[i].base < allocations[i].size) {
			*out = allocations[i];
			found = 1;
			break;
		}
	pthread_mutex_unlock(&allocation_lock);
	return (found);
}

static int
allocation_holds(const void *pointer)
{
	struct allocation a;

	return (allocation_find(pointer, &a) && a.type == cudaMemoryTypeDevice);
}

cudaError_t
cudaPointerGetAttributes(struct cudaPointerAttributes *attributes,
    const void *ptr)
{
	struct allocation a;

	if (attributes == NULL || ptr == NULL)
		return (cudart_fail(cudaErrorInvalidValue, "null pointer query"));
	if (!allocation_find(ptr, &a)) {
		a.type = cudaMemoryTypeUnregistered;
		a.device = -1;
	}
	attributes->type = a.type;
	attributes->device = a.device;
	attributes->devicePointer = a.type == cudaMemoryTypeDevice ? (void *)ptr : NULL;
	attributes->hostPointer = a.type == cudaMemoryTypeDevice ? NULL : (void *)ptr;
	return (cudaSuccess);
}

void
cudart_memory_drop_device(int device)
{
	size_t i = 0;

	pthread_mutex_lock(&allocation_lock);
	while (i < allocation_count) {
		if (allocations[i].device == device)
			allocations[i] = allocations[--allocation_count];
		else
			i++;
	}
	pthread_mutex_unlock(&allocation_lock);
}

cudaError_t
cudaMalloc(void **ptr, size_t size)
{
	CUdeviceptr device_pointer = 0;
	cudaError_t ready;
	CUresult result;
	int device;

	if (ptr == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the allocation output pointer is null"));
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	ready = cudart_context_ensure(&device);
	if (ready != cudaSuccess)
		return (ready);
	if (size == 0) {
		/* An allocation of no bytes succeeds and names nothing. */
		*ptr = NULL;
		return (cudaSuccess);
	}
	result = cuMemAlloc(&device_pointer, size);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver could not allocate memory on the device"));
	if (allocation_add((uintptr_t)device_pointer, size, device,
	    cudaMemoryTypeDevice) != 0) {
		(void)cuMemFree(device_pointer);
		return (cudart_fail(cudaErrorMemoryAllocation,
		    "host memory is exhausted; the allocation was released"));
	}
	*ptr = (void *)(uintptr_t)device_pointer;
	return (cudaSuccess);
}

cudaError_t
cudaFree(void *ptr)
{
	cudaError_t ready;
	CUresult result;

	if (ptr == NULL)
		return (cudaSuccess);
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	ready = cudart_context_ensure(NULL);
	if (ready != cudaSuccess)
		return (ready);
	result = cuMemFree((CUdeviceptr)(uintptr_t)ptr);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver did not release the memory on the device"));
	allocation_remove((uintptr_t)ptr);
	return (cudaSuccess);
}

cudaError_t
cudaMallocHost(void **ptr, size_t size)
{
	cudaError_t ready;
	CUresult result;
	void *memory = NULL;
	int device;

	if (ptr == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the allocation output pointer is null"));
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	ready = cudart_context_ensure(&device);
	if (ready != cudaSuccess)
		return (ready);
	if (size == 0) {
		*ptr = NULL;
		return (cudaSuccess);
	}
	result = cuMemHostAlloc(&memory, size, 0);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver could not allocate pinned host memory"));
	if (allocation_add((uintptr_t)memory, size, device,
	    cudaMemoryTypeHost) != 0) {
		(void)cuMemFreeHost(memory);
		return (cudart_fail(cudaErrorMemoryAllocation,
		    "could not record host allocation"));
	}
	*ptr = memory;
	return (cudaSuccess);
}

cudaError_t
cudaFreeHost(void *ptr)
{
	cudaError_t ready;
	CUresult result;

	if (ptr == NULL)
		return (cudaSuccess);
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	ready = cudart_context_ensure(NULL);
	if (ready != cudaSuccess)
		return (ready);
	result = cuMemFreeHost(ptr);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver did not release the pinned host memory"));
	allocation_remove((uintptr_t)ptr);
	return (cudaSuccess);
}

/*
 * The direction of a copy.  An explicit kind is checked against the pointers
 * the runtime knows: a host-side address that lies inside a device allocation
 * of the runtime contradicts the kind.  cudaMemcpyDefault is resolved from
 * the same knowledge: an address inside a device allocation is the device,
 * every other address is the host.
 */
static cudaError_t
copy_kind(const void *dst, const void *src, cudaMemcpyKind *kind)
{
	int dst_device, src_device;

	dst_device = allocation_holds(dst);
	src_device = allocation_holds(src);
	switch (*kind) {
	case cudaMemcpyDefault:
		if (dst_device && src_device)
			*kind = cudaMemcpyDeviceToDevice;
		else if (dst_device)
			*kind = cudaMemcpyHostToDevice;
		else if (src_device)
			*kind = cudaMemcpyDeviceToHost;
		else
			*kind = cudaMemcpyHostToHost;
		return (cudaSuccess);
	case cudaMemcpyHostToHost:
		if (dst_device || src_device)
			return (cudart_fail(cudaErrorInvalidMemcpyDirection,
			    "the copy kind is host to host, but a pointer lies "
			    "in device memory"));
		return (cudaSuccess);
	case cudaMemcpyHostToDevice:
		if (!dst_device)
			return (cudart_fail(cudaErrorInvalidValue,
			    "the copy kind is host to device, but the "
			    "destination is not device memory of the runtime"));
		if (src_device)
			return (cudart_fail(cudaErrorInvalidMemcpyDirection,
			    "the copy kind is host to device, but the source "
			    "lies in device memory"));
		return (cudaSuccess);
	case cudaMemcpyDeviceToHost:
		if (!src_device)
			return (cudart_fail(cudaErrorInvalidValue,
			    "the copy kind is device to host, but the source "
			    "is not device memory of the runtime"));
		if (dst_device)
			return (cudart_fail(cudaErrorInvalidMemcpyDirection,
			    "the copy kind is device to host, but the "
			    "destination lies in device memory"));
		return (cudaSuccess);
	case cudaMemcpyDeviceToDevice:
		if (!dst_device || !src_device)
			return (cudart_fail(cudaErrorInvalidValue,
			    "the copy kind is device to device, but a pointer "
			    "is not device memory of the runtime"));
		return (cudaSuccess);
	default:
		return (cudart_fail(cudaErrorInvalidValue,
		    "the copy kind is not one the runtime knows"));
	}
}

/* Make the copy the kind names, once the arguments are checked. */
static cudaError_t
copy_run(void *dst, const void *src, size_t count, cudaMemcpyKind kind)
{
	cudaError_t status;
	CUresult result;

	if (kind == cudaMemcpyHostToHost) {
		/* A copy between two host addresses is the runtime's own
		 * work; it needs no device and no driver. */
		if (count > 0)
			memmove(dst, src, count);
		return (cudaSuccess);
	}
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(NULL);
	if (status != cudaSuccess)
		return (status);
	switch (kind) {
	case cudaMemcpyHostToDevice:
		result = cuMemcpyHtoD((CUdeviceptr)(uintptr_t)dst, src, count);
		break;
	case cudaMemcpyDeviceToHost:
		result = cuMemcpyDtoH(dst, (CUdeviceptr)(uintptr_t)src, count);
		break;
	default:
		result = cuMemcpyDtoD((CUdeviceptr)(uintptr_t)dst,
		    (CUdeviceptr)(uintptr_t)src, count);
		break;
	}
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver refused the copy"));
	return (cudaSuccess);
}

cudaError_t
cudaMemcpy(void *dst, const void *src, size_t count, cudaMemcpyKind kind)
{
	cudaError_t status;

	if (dst == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the destination pointer is null"));
	if (src == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the source pointer is null"));
	status = copy_kind(dst, src, &kind);
	if (status != cudaSuccess)
		return (status);
	return (copy_run(dst, src, count, kind));
}

cudaError_t
cudaMemcpyAsync(void *dst, const void *src, size_t count, cudaMemcpyKind kind,
    cudaStream_t stream)
{
	if (dst == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the destination pointer is null"));
	if (src == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the source pointer is null"));
	if (stream != NULL)
		return (cudart_fail(cudaErrorInvalidResourceHandle,
		    "the runtime holds no stream of its own; only the default "
		    "stream exists"));
	/* The driver completes a copy before it returns, so the copy on the
	 * default stream is the synchronous copy. */
	return (cudaMemcpy(dst, src, count, kind));
}

cudaError_t
cudaMemset(void *dst, int value, size_t count)
{
	cudaError_t status;
	CUresult result;

	if (dst == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the destination pointer is null"));
	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(NULL);
	if (status != cudaSuccess)
		return (status);
	if (count == 0)
		return (cudaSuccess);
	/* The value is one byte: the runtime takes the low byte of the int,
	 * as the reference documents. */
	result = cuMemsetD8((CUdeviceptr)(uintptr_t)dst,
	    (unsigned char)(value & 0xff), count);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver refused to fill the memory"));
	return (cudaSuccess);
}

cudaError_t
cudaMemsetAsync(void *dst, int value, size_t count, cudaStream_t stream)
{
	if (dst == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the destination pointer is null"));
	if (stream != NULL)
		return (cudart_fail(cudaErrorInvalidResourceHandle,
		    "the runtime holds no stream of its own; only the default "
		    "stream exists"));
	return (cudaMemset(dst, value, count));
}
