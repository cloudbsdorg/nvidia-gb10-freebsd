/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The memory of the runtime.  The device memory of a program is allocated by
 * the driver; the runtime forwards each call to the driver call of the same
 * meaning and keeps one thing of its own: the list of the device allocations
 * it made.  The list answers two questions the driver call does not ask: which
 * side of a copy is the device (cudaMemcpyDefault names no side), and whether
 * a copy kind agrees with the pointers it was given.  The driver still checks
 * every address and every range itself.
 *
 * A copy between two host addresses is made by the runtime itself.  The
 * driver runs a launch and a copy to its end before it returns, so an
 * asynchronous call is its synchronous twin once the work queued before it on
 * its stream is done: the call waits for the stream (cuStreamSynchronize),
 * which also refuses a stream that was destroyed or never made, and then makes the copy.
 */
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cudart_internal.h"

/* One device allocation of the runtime, or the device address of a pinned
 * host allocation: the memory has one address for the host and another for
 * the device, and a copy that names the second one is a device copy. */
struct allocation {
	uintptr_t base;
	size_t size;
	int device;
};

static struct allocation *allocations;
static size_t allocation_count;
static size_t allocation_capacity;
static pthread_mutex_t allocation_lock = PTHREAD_MUTEX_INITIALIZER;

/* Record an allocation.  Time: O(1) amortized; Space: O(allocations). */
static int
allocation_add(uintptr_t base, size_t size, int device)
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
	allocation_count++;
	pthread_mutex_unlock(&allocation_lock);
	return (0);
}

/* Take the allocation that starts at base out of the table, into *entry;
 * 0 when there is none.  The entry goes before the driver frees the memory:
 * once it is free another thread can be given the same address, and the
 * record it makes must not be the one this call forgets.  Time:
 * O(allocations). */
static int
allocation_take(uintptr_t base, struct allocation *entry)
{
	size_t i;
	int found = 0;

	pthread_mutex_lock(&allocation_lock);
	for (i = 0; i < allocation_count; i++)
		if (allocations[i].base == base) {
			*entry = allocations[i];
			allocations[i] = allocations[--allocation_count];
			found = 1;
			break;
		}
	pthread_mutex_unlock(&allocation_lock);
	return (found);
}

/* The driver answered the free with an error: by its contract (cuMemFree)
 * nothing was released, the address is still taken and nobody can be given
 * it, so the record goes back.  The caller gets the error of the driver
 * either way; the reason says when the record could not be put back (the
 * table could not grow). */
static cudaError_t
allocation_restore(int taken, const struct allocation *entry, CUresult result,
    const char *what, const char *what_lost)
{
	if (taken && allocation_add(entry->base, entry->size,
	    entry->device) != 0)
		return (cudart_driver_fail(result, what_lost));
	return (cudart_driver_fail(result, what));
}

#ifdef CUDA_NATIVE_TESTING
/* Test seams: a call run right after the driver freed the memory, the number
 * of records in the table, and a record made or taken by the test. */
void (*cudart_after_free_hook)(void);

size_t
cudart_allocation_count(void)
{
	size_t count;

	pthread_mutex_lock(&allocation_lock);
	count = allocation_count;
	pthread_mutex_unlock(&allocation_lock);
	return (count);
}

/* What another thread that was given a freed address does to the table: it
 * records an allocation at that address; and the way to take it away. */
void
cudart_test_record(uintptr_t base, size_t size, int device)
{
	(void)allocation_add(base, size, device);
}

int
cudart_test_unrecord(uintptr_t base)
{
	struct allocation entry;

	return (allocation_take(base, &entry));
}

/* The size of the first record at an address; 0 when there is none. */
size_t
cudart_test_size(uintptr_t base)
{
	size_t i, size = 0;

	pthread_mutex_lock(&allocation_lock);
	for (i = 0; i < allocation_count && size == 0; i++)
		if (allocations[i].base == base)
			size = allocations[i].size;
	pthread_mutex_unlock(&allocation_lock);
	return (size);
}
#define AFTER_DRIVER_FREE() \
	do { \
		if (cudart_after_free_hook != NULL) \
			cudart_after_free_hook(); \
	} while (0)
#else
#define AFTER_DRIVER_FREE() do { } while (0)
#endif

/* Whether an address lies inside a device allocation of the runtime.
 * Time: O(allocations); Space: O(1). */
static int
allocation_holds(const void *pointer)
{
	uintptr_t address = (uintptr_t)pointer;
	size_t i;
	int found = 0;

	pthread_mutex_lock(&allocation_lock);
	for (i = 0; i < allocation_count; i++)
		if (address >= allocations[i].base &&
		    address - allocations[i].base < allocations[i].size) {
			found = 1;
			break;
		}
	pthread_mutex_unlock(&allocation_lock);
	return (found);
}

/* The device address of pinned host memory; the entry point is optional in
 * the driver, and a driver without it gives none. */
static CUresult
host_device_address(CUdeviceptr *alias, void *host)
{
	CUpointer_attribute list[1] = { CU_POINTER_ATTRIBUTE_DEVICE_POINTER };
	void *data[1] = { alias };

	/* what the driver gives any pinned memory, mapped or not: the
	 * attribute of the pointer, not cuMemHostGetDevicePointer, which
	 * answers only for memory made with the DEVICEMAP flag */
	if (cudart_driver_api.cuPointerGetAttributes == NULL)
		return (CUDA_ERROR_NOT_SUPPORTED);
	return (cuPointerGetAttributes(1, list, data,
	    (CUdeviceptr)(uintptr_t)host));
}

/*
 * Whether the driver knows the address as device memory: memory of the
 * driver itself, or the device address of pinned host memory that the driver
 * made (a program that uses both APIs).  The driver is asked only when it is
 * loaded already, or when load is set; a driver that does not start knows no
 * such memory.  Time: O(allocations of the driver); Space: O(1).
 */
static int
driver_holds(const void *pointer, int load)
{
	CUpointer_attribute list[2] = { CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
	    CU_POINTER_ATTRIBUTE_HOST_POINTER };
	unsigned int type = 0;
	void *host = NULL;
	void *data[2] = { &type, &host };

	if (cudart_driver_api.cuPointerGetAttributes == NULL &&
	    (!load || cudart_driver_init() != CUDA_SUCCESS))
		return (0);
	if (cuPointerGetAttributes(2, list, data,
	    (CUdeviceptr)(uintptr_t)pointer) != CUDA_SUCCESS)
		return (0);
	if (type == CU_MEMORYTYPE_DEVICE)
		return (1);
	/* Pinned host memory seen by its device address: the host address of
	 * the same byte is another one. */
	return (type == CU_MEMORYTYPE_HOST && host != NULL && host != pointer);
}

/* The bytes from an address to the end of the device memory the driver knows
 * (made by the driver itself, or the device address of pinned host memory),
 * when the driver is loaded already; 0 for any other address.  Time:
 * O(allocations of the driver); Space: O(1). */
static size_t
driver_span(const void *pointer)
{
	CUpointer_attribute list[2] = { CU_POINTER_ATTRIBUTE_RANGE_START_ADDR,
	    CU_POINTER_ATTRIBUTE_RANGE_SIZE };
	CUdeviceptr base = 0;
	size_t size = 0, used;
	void *data[2] = { &base, &size };
	uintptr_t address = (uintptr_t)pointer;

	if (!driver_holds(pointer, 0))
		return (0);
	if (cuPointerGetAttributes(2, list, data, (CUdeviceptr)address) !=
	    CUDA_SUCCESS || address < base || address - base >= size)
		return (0);
	used = (size_t)(address - base);
	return (size - used);
}

/* The bytes from an address to the end of the device allocation of the
 * runtime that holds it; 0 when no allocation holds it.  Time:
 * O(allocations); Space: O(1). */
size_t
cudart_allocation_span(const void *pointer)
{
	uintptr_t address = (uintptr_t)pointer;
	size_t i, span = 0;

	pthread_mutex_lock(&allocation_lock);
	for (i = 0; i < allocation_count; i++)
		if (address >= allocations[i].base &&
		    address - allocations[i].base < allocations[i].size) {
			span = allocations[i].size -
			    (size_t)(address - allocations[i].base);
			break;
		}
	pthread_mutex_unlock(&allocation_lock);
	return (span != 0 ? span : driver_span(pointer));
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
	if (allocation_add((uintptr_t)device_pointer, size, device) != 0) {
		(void)cuMemFree(device_pointer);
		return (cudart_fail(cudaErrorMemoryAllocation,
		    "host memory is exhausted; the allocation was released"));
	}
	*ptr = (void *)(uintptr_t)device_pointer;
	return (cudaSuccess);
}

/* Global-memory transaction width for coalesced access on the native
 * targets (CUDA C++ Best Practices Guide, Coalesced Access to Global Memory). */
#define CUDART_PITCH_ALIGNMENT_BYTES 32

cudaError_t
cudaMallocPitch(void **devPtr, size_t *pitch, size_t width, size_t height)
{
	size_t remainder, row_pitch = width;
	cudaError_t status;

	if (devPtr == NULL || pitch == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "a pitched allocation output pointer is null"));
	remainder = width % CUDART_PITCH_ALIGNMENT_BYTES;
	if (remainder != 0) {
		size_t padding = CUDART_PITCH_ALIGNMENT_BYTES - remainder;

		if (width > SIZE_MAX - padding)
			return (cudart_fail(cudaErrorInvalidValue,
			    "the aligned row width is too large"));
		row_pitch += padding;
	}
	if (height != 0 && row_pitch > SIZE_MAX / height)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the pitched allocation size is too large"));

	status = cudaMalloc(devPtr, row_pitch * height);
	if (status == cudaSuccess)
		*pitch = row_pitch;
	return (status);
}

cudaError_t
cudaMalloc3D(struct cudaPitchedPtr *pitchedDevPtr, struct cudaExtent extent)
{
	struct cudaPitchedPtr volume =
	    make_cudaPitchedPtr(NULL, 0, extent.width, extent.height);
	size_t rows;
	cudaError_t status;

	if (pitchedDevPtr == NULL)
		return (cudart_fail(cudaErrorInvalidValue, "the volume output pointer is null"));
	if (extent.width != 0 && extent.height != 0 &&
	    extent.depth > SIZE_MAX / extent.height)
		return (cudart_fail(cudaErrorInvalidValue, "the volume has too many rows"));

	rows = extent.width != 0 ? extent.height * extent.depth : 0;
	status = cudaMallocPitch(&volume.ptr, &volume.pitch, extent.width, rows);
	if (status == cudaSuccess)
		*pitchedDevPtr = volume;
	return (status);
}

cudaError_t
cudaFree(void *ptr)
{
	cudaError_t ready;
	struct allocation held = { 0 };
	CUresult result;
	int taken;

	if (ptr == NULL)
		return (cudaSuccess);
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	ready = cudart_context_ensure(NULL);
	if (ready != cudaSuccess)
		return (ready);
	/* The record goes first: once the driver has freed the memory another
	 * thread can be given the address, and its record must not be the one
	 * this call forgets.  When the driver refuses, nothing was freed and
	 * the record goes back. */
	taken = allocation_take((uintptr_t)ptr, &held);
	result = cuMemFree((CUdeviceptr)(uintptr_t)ptr);
	if (result != CUDA_SUCCESS)
		return (allocation_restore(taken, &held, result,
		    "the driver did not release the memory on the device",
		    "the driver did not release the memory on the device, and "
		    "the record of it could not be put back"));
	AFTER_DRIVER_FREE();
	return (cudaSuccess);
}

cudaError_t
cudaMallocHost(void **ptr, size_t size)
{
	return (cudaHostAlloc(ptr, size, cudaHostAllocDefault));
}

cudaError_t
cudaHostAlloc(void **ptr, size_t size, unsigned int flags)
{
	const unsigned int known_flags = cudaHostAllocPortable |
	    cudaHostAllocMapped | cudaHostAllocWriteCombined;
	cudaError_t ready;
	CUdeviceptr alias = 0;
	CUresult result;
	void *memory = NULL;
	int device = 0;

	if (ptr == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the allocation output pointer is null"));
	if ((flags & ~known_flags) != 0)
		return (cudart_fail(cudaErrorInvalidValue,
		    "unknown host allocation flags"));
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
	/* The flags of the runtime are the flags of the driver, bit for bit
	 * (portable 1, mapped 2, write-combined 4). */
	result = cuMemHostAlloc(&memory, size, flags);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver could not allocate pinned host memory"));
	/* A device address that is another one than the host address is what
	 * a copy has to know; memory with none (not mapped, or one address for
	 * both) is ordinary pinned host memory. */
	if (host_device_address(&alias, memory) == CUDA_SUCCESS &&
	    alias != (CUdeviceptr)(uintptr_t)memory &&
	    allocation_add((uintptr_t)alias, size, device) != 0) {
		(void)cuMemFreeHost(memory);
		return (cudart_driver_fail(CUDA_ERROR_OUT_OF_MEMORY,
		    "the device address of the pinned host memory is not kept"));
	}
	*ptr = memory;
	return (cudaSuccess);
}

cudaError_t
cudaFreeHost(void *ptr)
{
	cudaError_t ready;
	CUdeviceptr alias = 0;
	struct allocation held = { 0 };
	CUresult result;
	int taken;

	if (ptr == NULL)
		return (cudaSuccess);
	ready = cudart_driver_ready();
	if (ready != cudaSuccess)
		return (ready);
	ready = cudart_context_ensure(NULL);
	if (ready != cudaSuccess)
		return (ready);
	if (host_device_address(&alias, ptr) != CUDA_SUCCESS)
		alias = 0;
	taken = alias != 0 && allocation_take((uintptr_t)alias, &held);
	result = cuMemFreeHost(ptr);
	if (result != CUDA_SUCCESS)
		return (allocation_restore(taken, &held, result,
		    "the driver did not release the pinned host memory",
		    "the driver did not release the pinned host memory, and "
		    "the record of its device address could not be put back"));
	AFTER_DRIVER_FREE();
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
	int load = *kind != cudaMemcpyHostToHost;

	dst_device = allocation_holds(dst) || driver_holds(dst, load);
	src_device = allocation_holds(src) || driver_holds(src, load);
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

/* The work queued before a call on its stream is done: a stream that was
 * destroyed or never made is refused, the null stream is the default stream,
 * and a stream that waits for an event waits for it. */
cudaError_t
cudart_stream_order(cudaStream_t stream)
{
	cudaError_t status;
	CUresult result;

	status = cudart_driver_ready();
	if (status != cudaSuccess)
		return (status);
	status = cudart_context_ensure(NULL);
	if (status != cudaSuccess)
		return (status);
	result = cuStreamSynchronize(stream);
	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    "the driver could not order the call after its stream"));
	return (cudaSuccess);
}

cudaError_t
cudaMemcpyAsync(void *dst, const void *src, size_t count, cudaMemcpyKind kind,
    cudaStream_t stream)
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
	/* A copy between two host addresses on the default stream is the
	 * runtime's own and needs no device. */
	if (kind != cudaMemcpyHostToHost || stream != NULL) {
		status = cudart_stream_order(stream);
		if (status != cudaSuccess)
			return (status);
	}
	return (copy_run(dst, src, count, kind));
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
	cudaError_t status;

	if (dst == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the destination pointer is null"));
	status = cudart_stream_order(stream);
	if (status != cudaSuccess)
		return (status);
	return (cudaMemset(dst, value, count));
}
