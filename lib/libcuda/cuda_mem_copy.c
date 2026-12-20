/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The copies and the fills of the memory of a device.  The copies are made
 * by the CPU, through the mapping the provider made: there is no copy
 * engine and no work is submitted to the GPU.  A range that runs over the
 * end of an allocation is an invalid value and copies nothing.
 */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda_mem_internal.h"
#include "cuda_vmm_internal.h"
#include "cuda_sync_internal.h"
#include "cuda_registry_internal.h"

/* The allocation of the specified context that holds a device
 * address, in use by the call until cuda_registry_release(): a free of it
 * waits.  The result is the reason of the failure when there is none.  A
 * mapping of the virtual memory calls is used only as far as its access
 * allows: a read needs read access and a write needs read and write. */
static cuda_allocation *
allocation_in(CUcontext context, CUdeviceptr pointer, int write, CUresult *result)
{
	cuda_allocation *allocation;

	if (context == NULL) {
		*result = CUDA_ERROR_INVALID_CONTEXT;
		return (NULL);
	}
	allocation = cuda_registry_acquire_at(pointer, context, result);
	if (allocation != NULL && !cuda_vmm_access_ok(allocation, write)) {
		cuda_registry_release(allocation);
		cuda_reason_set(write ? "the destination is a mapping without "
		    "write access: call cuMemSetAccess with "
		    "CU_MEM_ACCESS_FLAGS_PROT_READWRITE for this device" :
		    "the source is a mapping without read access: call "
		    "cuMemSetAccess with CU_MEM_ACCESS_FLAGS_PROT_READ for this "
		    "device");
		*result = CUDA_ERROR_INVALID_VALUE;
		return (NULL);
	}
	return (allocation);
}

static cuda_allocation *
allocation_for(CUdeviceptr pointer, int write, CUresult *result)
{
	return (allocation_in(cuda_current_context(), pointer, write, result));
}

/* The copy of a range of one allocation into another, or out of one, and
 * the fill of a range of one allocation.  The range must lie inside the
 * allocation: a copy that runs over the end of the memory is an invalid
 * value and copies nothing. */
static CUresult
copy_range(cuda_allocation *allocation, uint64_t offset, void *buffer,
    size_t bytes, int write)
{
	const cuda_mem_ops *ops = cuda_mem_backend(allocation->context);

	if (ops == NULL)
		return (cuda_mem_not_supported(CUDA_MEM_NO_BACKEND_REASON));
	if (offset > allocation->bytes ||
	    bytes > allocation->bytes - offset)
		return (CUDA_ERROR_INVALID_VALUE);
	offset += allocation->object_offset;
	if (write)
		return (ops->write(allocation->object, offset, buffer, bytes));
	return (ops->read(allocation->object, offset, buffer, bytes));
}

static CUresult
cuMemcpyHtoD_body(CUdeviceptr dstDevice, const void *srcHost, size_t ByteCount)
{
	cuda_allocation *allocation, *host;
	CUresult result;

	if (srcHost == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (ByteCount == 0)
		return (CUDA_SUCCESS);
	/* A registered host buffer is in use as long as the copy runs: it is
	 * taken first, so a free of it that comes later waits. */
	host = cuda_registry_acquire_host(srcHost, ByteCount);
	allocation = allocation_for(dstDevice, 1, &result);
	if (allocation == NULL) {
		if (host != NULL)
			cuda_registry_release(host);
		return (result);
	}
	result = copy_range(allocation, (uint64_t)(dstDevice -
	    allocation->device_ptr), (void *)(uintptr_t)srcHost, ByteCount, 1);
	if (host != NULL)
		cuda_registry_release(host);
	cuda_registry_release(allocation);
	return (result);
}

static CUresult
cuMemcpyDtoH_body(void *dstHost, CUdeviceptr srcDevice, size_t ByteCount)
{
	cuda_allocation *allocation, *host;
	CUresult result;

	if (dstHost == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	if (ByteCount == 0)
		return (CUDA_SUCCESS);
	host = cuda_registry_acquire_host(dstHost, ByteCount);
	allocation = allocation_for(srcDevice, 0, &result);
	if (allocation == NULL) {
		if (host != NULL)
			cuda_registry_release(host);
		return (result);
	}
	result = copy_range(allocation, (uint64_t)(srcDevice -
	    allocation->device_ptr), dstHost, ByteCount, 0);
	if (host != NULL)
		cuda_registry_release(host);
	cuda_registry_release(allocation);
	return (result);
}

#ifdef CUDA_NATIVE_TESTING
static _Thread_local bool fail_staging;

void
cuda_test_copy_oom(void)
{
	fail_staging = true;
}
#endif

static void *
staging_buffer(size_t bytes)
{
#ifdef CUDA_NATIVE_TESTING
	if (fail_staging) {
		fail_staging = false;
		return (NULL);
	}
#endif
	return (malloc(bytes));
}

static CUresult
copy_devices(CUdeviceptr dstDevice, CUcontext dstContext,
    CUdeviceptr srcDevice, CUcontext srcContext,
    size_t ByteCount)
{
	cuda_allocation *source, *destination;
	unsigned char *buffer;
	CUresult result;

	if (ByteCount == 0)
		return (CUDA_SUCCESS);
	source = allocation_in(srcContext, srcDevice, 0, &result);
	if (source == NULL)
		return (result);
	destination = allocation_in(dstContext, dstDevice, 1, &result);
	if (destination == NULL) {
		cuda_registry_release(source);
		return (result);
	}
	if (ByteCount > source->bytes - (srcDevice - source->device_ptr) ||
	    ByteCount > destination->bytes - (dstDevice - destination->device_ptr)) {
		cuda_registry_release(destination);
		cuda_registry_release(source);
		return (CUDA_ERROR_INVALID_VALUE);
	}
	buffer = staging_buffer(ByteCount);
	if (buffer == NULL)
		result = CUDA_ERROR_OUT_OF_MEMORY;
	else {
		result = copy_range(source, (uint64_t)(srcDevice -
		    source->device_ptr), buffer, ByteCount, 0);
		if (result == CUDA_SUCCESS)
			result = copy_range(destination, (uint64_t)(dstDevice -
			    destination->device_ptr), buffer, ByteCount, 1);
		free(buffer);
	}
	cuda_registry_release(destination);
	cuda_registry_release(source);
	return (result);
}

static CUresult
cuMemsetD8_body(CUdeviceptr dstDevice, unsigned char ui, size_t N)
{
	cuda_allocation *allocation;
	unsigned char *buffer;
	CUresult result;

	if (N == 0)
		return (CUDA_SUCCESS);
	allocation = allocation_for(dstDevice, 1, &result);
	if (allocation == NULL)
		return (result);
	buffer = malloc(N);
	if (buffer == NULL) {
		cuda_registry_release(allocation);
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	memset(buffer, ui, N);
	result = copy_range(allocation, (uint64_t)(dstDevice -
	    allocation->device_ptr), buffer, N, 1);
	cuda_registry_release(allocation);
	free(buffer);
	return (result);
}

/* Bound the stack buffer independently of the size of the allocation. */
#define FILL_CHUNK_WORDS 512

CUresult
cuda_mem_fill16(CUdeviceptr dst, unsigned short value, size_t count)
{
	unsigned short chunk[FILL_CHUNK_WORDS];
	cuda_allocation *allocation;
	CUresult result;
	size_t i, n;
	uint64_t offset;

	if (count == 0)
		return (CUDA_SUCCESS);
	if (dst % sizeof(value) != 0)
		return (CUDA_ERROR_INVALID_VALUE);
	allocation = allocation_for(dst, 1, &result);
	if (allocation == NULL)
		return (result);
	offset = dst - allocation->device_ptr;
	/* The lookup established offset < bytes. Check the whole range
	 * before any write, without multiplying an unchecked count. */
	if (count > (allocation->bytes - offset) / sizeof(value)) {
		cuda_registry_release(allocation);
		return (CUDA_ERROR_INVALID_VALUE);
	}
	for (i = 0; i < count && i < FILL_CHUNK_WORDS; i++)
		chunk[i] = value;
	/* Time: O(count). Space: O(1). */
	while (count != 0) {
		n = count < FILL_CHUNK_WORDS ? count : FILL_CHUNK_WORDS;
		result = copy_range(allocation, offset, chunk,
		    n * sizeof(value), 1);
		if (result != CUDA_SUCCESS)
			break;
		count -= n;
		offset += n * sizeof(value);
	}
	cuda_registry_release(allocation);
	return (result);
}

static CUresult
cuMemsetD32_body(CUdeviceptr dstDevice, unsigned int ui, size_t N)
{
	cuda_allocation *allocation;
	unsigned int *buffer;
	size_t bytes, i;
	CUresult result;

	/* The count is a count of 32-bit elements. */
	if (N > (size_t)-1 / sizeof(unsigned int))
		return (CUDA_ERROR_INVALID_VALUE);
	if (N == 0)
		return (CUDA_SUCCESS);
	bytes = N * sizeof(unsigned int);
	allocation = allocation_for(dstDevice, 1, &result);
	if (allocation == NULL)
		return (result);
	buffer = malloc(bytes);
	if (buffer == NULL) {
		cuda_registry_release(allocation);
		return (CUDA_ERROR_OUT_OF_MEMORY);
	}
	for (i = 0; i < N; i++)
		buffer[i] = ui;
	result = copy_range(allocation, (uint64_t)(dstDevice -
	    allocation->device_ptr), (unsigned char *)buffer, bytes, 1);
	cuda_registry_release(allocation);
	free(buffer);
	return (result);
}

CUresult
cuMemcpyHtoD(CUdeviceptr dstDevice, const void *srcHost, size_t ByteCount)
{
	CUresult result;
	int old;

	old = cuda_mem_cancel_off();
	result = cuMemcpyHtoD_body(dstDevice, srcHost, ByteCount);
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuMemcpyDtoH(void *dstHost, CUdeviceptr srcDevice, size_t ByteCount)
{
	CUresult result;
	int old;

	old = cuda_mem_cancel_off();
	result = cuMemcpyDtoH_body(dstHost, srcDevice, ByteCount);
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuMemcpyDtoD(CUdeviceptr dstDevice, CUdeviceptr srcDevice, size_t ByteCount)
{
	CUcontext context = cuda_current_context();
	CUresult result;
	int old;

	old = cuda_mem_cancel_off();
	result = copy_devices(dstDevice, context, srcDevice, context, ByteCount);
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuMemsetD8(CUdeviceptr dstDevice, unsigned char ui, size_t N)
{
	CUresult result;
	int old;

	old = cuda_mem_cancel_off();
	result = cuMemsetD8_body(dstDevice, ui, N);
	cuda_mem_cancel_restore(old);
	return (result);
}

CUresult
cuMemsetD32(CUdeviceptr dstDevice, unsigned int ui, size_t N)
{
	CUresult result;
	int old;

	old = cuda_mem_cancel_off();
	result = cuMemsetD32_body(dstDevice, ui, N);
	cuda_mem_cancel_restore(old);
	return (result);
}

/* Stage through the CPU mappings, without changing the thread binding or
 * requiring either device to map the other device's memory. */
CUresult
cuMemcpyPeerAsync(CUdeviceptr dstDevice, CUcontext dstContext,
    CUdeviceptr srcDevice, CUcontext srcContext, size_t ByteCount,
    CUstream hStream)
{
	struct CUstream_st *held = NULL;
	CUcontext current;
	CUresult result;
	int old;

	result = cuda_registry_result();
	if (result != CUDA_SUCCESS)
		return (result);
	current = cuda_current_context();
	if (current == NULL)
		return (CUDA_ERROR_INVALID_CONTEXT);
	pthread_mutex_lock(&cuda_registry_lock);
	if (cuda_context_lookup_locked(srcContext) == NULL ||
	    cuda_context_lookup_locked(dstContext) == NULL)
		result = CUDA_ERROR_INVALID_CONTEXT;
	pthread_mutex_unlock(&cuda_registry_lock);
	if (result != CUDA_SUCCESS)
		return (result);
	old = cuda_mem_cancel_off();
	result = cuda_stream_run_begin(hStream, current, &held);
	if (result == CUDA_SUCCESS) {
		result = copy_devices(dstDevice, dstContext, srcDevice,
		    srcContext, ByteCount);
		cuda_stream_release(held);
	}
	cuda_mem_cancel_restore(old);
	return (result);
}

/* A chunk contains complete elements for each supported width. */
enum { FILL_CHUNK_BYTES = FILL_CHUNK_WORDS * sizeof(unsigned short) };

static CUresult
fill_row(cuda_allocation *allocation, uint64_t offset, unsigned char *chunk,
    size_t bytes)
{
	while (bytes != 0) {
		size_t n = bytes < FILL_CHUNK_BYTES ? bytes : FILL_CHUNK_BYTES;
		CUresult result = copy_range(allocation, offset, chunk, n, 1);

		if (result != CUDA_SUCCESS)
			return (result);
		bytes -= n;
		offset += n;
	}
	return (CUDA_SUCCESS);
}

static CUresult
fill_rectangle(cuda_allocation *allocation, uint64_t offset, size_t pitch,
    const void *value, size_t size, size_t bytes, size_t height)
{
	unsigned char chunk[FILL_CHUNK_BYTES];
	uint64_t available = allocation->bytes - offset;
	CUresult result = CUDA_SUCCESS;

	/* Validate the last row before writing the first. */
	if (bytes > available || height - 1 > (available - bytes) / pitch)
		return (CUDA_ERROR_INVALID_VALUE);
	if (value == NULL)
		return (CUDA_SUCCESS);
	for (size_t i = 0; i < sizeof(chunk) && i < bytes; i += size)
		memcpy(chunk + i, value, size);
	for (size_t row = 0; row < height; row++) {
		result = fill_row(allocation, offset + row * pitch, chunk, bytes);
		if (result != CUDA_SUCCESS)
			break;
	}
	return (result);
}

CUresult
cuda_mem_fill_rows(CUdeviceptr dst, size_t pitch, const void *value,
    size_t size, size_t width, size_t height)
{
	cuda_allocation *allocation;
	CUresult result;

	if (width == 0 || height == 0)
		return (CUDA_SUCCESS);
	if (dst % size != 0 || pitch % size != 0 || width > pitch / size)
		return (CUDA_ERROR_INVALID_VALUE);
	allocation = allocation_for(dst, 1, &result);
	if (allocation == NULL)
		return (result);
	result = fill_rectangle(allocation, dst - allocation->device_ptr,
	    pitch, value, size, width * size, height);
	cuda_registry_release(allocation);
	return (result);
}
