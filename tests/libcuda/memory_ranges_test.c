/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Device allocation extents, host aliases and stream-ordered halfword fills.
 */
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <time.h>
#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "t.h"

/* A fill long enough to exercise both full chunks and a partial tail. */
#define WORD_COUNT 4099
/* Distinct bytes expose accidental byte fills. */
#define PATTERN 0xa15cU
/* Host address translation reserves all flag bits. */
#define RESERVED_FLAG 1U

static void
check_unavailable(CUresult want)
{
	CUdeviceptr address;
	unsigned char byte;

	CHECK_EQ(cuMemGetAddressRange(&address, NULL, 0), want);
	CHECK_EQ(cuMemHostGetDevicePointer(&address, &byte, 0), want);
	CHECK_EQ(cuMemsetD16(0, PATTERN, 1), want);
	CHECK_EQ(cuMemsetD16Async(0, PATTERN, 1, NULL), want);
}

/* The contract of the frees: an error means nothing was released, the
 * pointer is still valid and can be freed again; success means released. */
static void
check_free_contract(CUcontext owner)
{
	CUdeviceptr pointer = 0;
	void *host = NULL;
	unsigned char byte = 0;

	CHECK_EQ(cuMemAlloc(&pointer, WORD_COUNT), CUDA_SUCCESS);
	/* a pointer into the middle of the allocation is no pointer to free */
	CHECK_EQ(cuMemFree(pointer + 1), CUDA_ERROR_INVALID_VALUE);
	/* no current context: refused, the allocation is untouched */
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(pointer), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(owner), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8(pointer, 7, WORD_COUNT), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&byte, pointer, 1), CUDA_SUCCESS);
	CHECK_EQ(byte, 7);
	/* the refusals did not release it: it frees once, and then it is gone */
	CHECK_EQ(cuMemFree(pointer), CUDA_SUCCESS);
	CHECK(cuMemFree(pointer) != CUDA_SUCCESS);
	CHECK_EQ(cuMemHostAlloc(&host, WORD_COUNT, 0), CUDA_SUCCESS);
	if (host == NULL)
		return;
	CHECK_EQ(cuMemFreeHost((char *)host + 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(host), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(owner), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
	CHECK(cuMemFreeHost(host) != CUDA_SUCCESS);
}

static void
check_host(CUcontext owner, CUcontext other)
{
	unsigned char registered;
	CUdeviceptr alias = 0, inside = 0;
	void *host = NULL;
	unsigned short word = 0;

	CHECK_EQ(cuMemHostAlloc(&host, sizeof(word), CU_MEMHOSTALLOC_DEVICEMAP), CUDA_SUCCESS);
	if (host == NULL)
		return;
	CHECK_EQ(cuMemHostGetDevicePointer(NULL, host, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, NULL, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, host, RESERVED_FLAG),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, (char *)host + sizeof(word),
	    0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(alias, 0);
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, host, 0), CUDA_SUCCESS);
	CHECK(alias != 0);
	CHECK_EQ(cuMemHostGetDevicePointer(&inside, (char *)host + 1, 0),
	    CUDA_SUCCESS);
	CHECK_EQ(inside, alias + 1);
	CHECK_EQ(cuMemsetD16Async(alias, PATTERN, 1, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(NULL), CUDA_SUCCESS);
	memcpy(&word, host, sizeof(word));
	CHECK_EQ(word, PATTERN);
	CHECK_EQ(cuMemGetAddressRange(&inside, NULL, alias),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetCurrent(other), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetDevicePointer(&inside, host, 0),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(owner), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetDevicePointer(&inside, &registered, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(&registered, sizeof(registered), 0),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetDevicePointer(&inside, &registered, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostUnregister(&registered), CUDA_SUCCESS);
}

/* These addresses have owners other than cuMemAlloc. */
static void
check_special_ranges(void)
{
	static const char module_text[] =
	    ".version 7.8\n.target sm_80\n.address_size 64\n"
	    ".visible .global .align 4 .u32 counter;\n"
	    ".visible .entry plain() { ret; }\n";
	CUmodule module = NULL;
	CUdeviceptr address = 0, base = 0;
	CUmemAllocationProp prop = { .type = CU_MEM_ALLOCATION_TYPE_PINNED,
	    .location = { .type = CU_MEM_LOCATION_TYPE_DEVICE } };
	CUmemGenericAllocationHandle handle = 0;
	size_t gran = 0;

	CHECK_EQ(cuModuleLoadData(&module, module_text), CUDA_SUCCESS);
	CHECK_EQ(cuModuleGetGlobal(&address, NULL, module, "counter"), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAddressRange(&base, NULL, address),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAllocationGranularity(&gran, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressReserve(&address, gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemCreate(&handle, gran, &prop, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(address, gran, 0, handle, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAddressRange(&base, NULL, address),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD16Async(address, PATTERN, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(address, gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(handle), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(address, gran), CUDA_SUCCESS);
}

/* Use a local copy of the fake provider while the only thread is in
 * this test. A failed wait must precede any write, and either failure
 * must release the stream and allocation. */
static CUresult
wait_error(void *context, void *stream)
{
	(void)context;
	(void)stream;
	return (CUDA_ERROR_NOT_READY);
}

static CUresult
write_error(void *object, uint64_t offset, const void *buffer, size_t bytes)
{
	(void)object;
	(void)offset;
	(void)buffer;
	(void)bytes;
	return (CUDA_ERROR_UNKNOWN);
}

static void
check_provider_errors(CUcontext owner, CUdeviceptr d, CUstream stream)
{
	const cuda_provider *original = owner->device->provider;
	cuda_provider local = *original;
	cuda_mem_ops memory = *original->mem;
	cuda_sync_ops sync = *original->sync;

	memory.write = write_error;
	sync.stream_synchronize = wait_error;
	local.mem = &memory;
	local.sync = &sync;
	owner->device->provider = &local;
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, 1, stream), CUDA_ERROR_NOT_READY);
	local.sync = original->sync;
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, 1, stream), CUDA_ERROR_UNKNOWN);
	owner->device->provider = original;
}

/* Start a free inside the first write. Once the address has left the
 * registry, only a copy holding the allocation can finish the next row. */
static struct {
	CUcontext owner;
	CUdeviceptr ptr;
	pthread_t worker;
	CUresult result;
	unsigned writes;
	int started;
} retiring;

static void *
free_during_copy(void *arg)
{
	(void)arg;
	retiring.result = cuCtxSetCurrent(retiring.owner);
	if (retiring.result == CUDA_SUCCESS)
		retiring.result = cuMemFree(retiring.ptr);
	return (NULL);
}

static CUresult
observe_write(void *object, uint64_t offset, const void *buffer, size_t bytes)
{
	const time_t timeout_seconds = 10;
	time_t deadline = time(NULL) + timeout_seconds;
	CUdeviceptr base;

	(void)object;
	(void)buffer;
	CHECK_EQ(offset, retiring.writes * bytes);
	if (retiring.writes++ != 0)
		return (CUDA_SUCCESS);
	if (pthread_create(&retiring.worker, NULL, free_during_copy, NULL) != 0)
		return (CUDA_ERROR_UNKNOWN);
	retiring.started = 1;
	while (cuMemGetAddressRange(&base, NULL, retiring.ptr) == CUDA_SUCCESS) {
		if (time(NULL) >= deadline)
			return (CUDA_ERROR_NOT_READY);
		sched_yield();
	}
	return (CUDA_SUCCESS);
}

static void
check_volume_lifetime(CUcontext owner)
{
	const cuda_provider *original = owner->device->provider;
	cuda_provider local = *original;
	cuda_mem_ops memory = *original->mem;
	unsigned words[] = { 1, 2 };
	CUDA_MEMCPY2D copy = {
		.srcMemoryType = CU_MEMORYTYPE_HOST, .srcHost = words,
		.dstMemoryType = CU_MEMORYTYPE_DEVICE,
		.srcPitch = sizeof(*words), .dstPitch = sizeof(*words),
		.WidthInBytes = sizeof(*words), .Height = sizeof(words) / sizeof(*words)
	};

	retiring.owner = owner;
	CHECK_EQ(cuMemAlloc(&retiring.ptr, sizeof(words)), CUDA_SUCCESS);
	copy.dstDevice = retiring.ptr;
	memory.write = observe_write;
	local.mem = &memory;
	owner->device->provider = &local;
	CHECK_EQ(cuMemcpy2D(&copy), CUDA_SUCCESS);
	if (retiring.started)
		CHECK_EQ(pthread_join(retiring.worker, NULL), 0);
	owner->device->provider = original;
	CHECK_EQ(retiring.result, CUDA_SUCCESS);
	CHECK_EQ(retiring.writes, copy.Height);
}

static void
check_device(CUcontext owner, CUcontext other)
{
	unsigned short words[WORD_COUNT] = { 0 };
	CUdeviceptr d = 0, base = 0;
	CUstream stream = NULL;
	size_t bytes = 0, i;

	CHECK_EQ(cuMemAlloc(&d, sizeof(words)), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAddressRange(&base, &bytes, d + sizeof(words) - 1),
	    CUDA_SUCCESS);
	CHECK_EQ(base, d);
	CHECK_EQ(bytes, sizeof(words));
	CHECK_EQ(cuMemGetAddressRange(NULL, &bytes, d), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAddressRange(&base, NULL, d), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAddressRange(NULL, NULL, d), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAddressRange(&base, &bytes, d + sizeof(words)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(base, d);
	CHECK_EQ(bytes, sizeof(words));
	CHECK_EQ(cuStreamCreate(&stream, CU_STREAM_DEFAULT), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(other), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAddressRange(&base, &bytes, d),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemsetD16(d, PATTERN, 1), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, 1, NULL),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, 1, stream),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(owner), CUDA_SUCCESS);
	check_provider_errors(owner, d, stream);
	CHECK_EQ(cuMemsetD16(d, PATTERN, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD16(d + 1, PATTERN, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD16(d, PATTERN, SIZE_MAX), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD16(d, PATTERN, WORD_COUNT), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(words, d, sizeof(words)), CUDA_SUCCESS);
	for (i = 0; i < WORD_COUNT; i++)
		CHECK_EQ(words[i], PATTERN);
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, 0, stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD16Async(d + 1, PATTERN, 1, stream),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, SIZE_MAX / sizeof(*words) + 1,
	    stream), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD8(d, 0, sizeof(words)), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, WORD_COUNT + 1, stream),
	    CUDA_ERROR_INVALID_VALUE);
	/* An overrun must fail before writing even the first full chunk. */
	CHECK_EQ(cuMemcpyDtoH(words, d, sizeof(words)), CUDA_SUCCESS);
	for (i = 0; i < WORD_COUNT; i++)
		CHECK_EQ(words[i], 0);
	CHECK_EQ(cuMemsetD16Async(d + sizeof(*words), PATTERN, WORD_COUNT - 1,
	    stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoHAsync(words, d, sizeof(words), stream), CUDA_SUCCESS);
	CHECK_EQ(cuStreamSynchronize(stream), CUDA_SUCCESS);
	CHECK_EQ(words[0], 0);
	for (i = 1; i < WORD_COUNT; i++)
		CHECK_EQ(words[i], PATTERN);
	CHECK_EQ(cuStreamDestroy(stream), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, 1, stream),
	    CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAddressRange(&base, &bytes, d), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD16(d, PATTERN, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD16Async(d, PATTERN, 1, NULL), CUDA_ERROR_INVALID_VALUE);
}

int
main(void)
{
	CUcontext owner = NULL, other = NULL;

	check_unavailable(CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	check_unavailable(CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&owner, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(owner), CUDA_SUCCESS);
	check_free_contract(owner);
	check_host(owner, other);
	check_device(owner, other);
	check_volume_lifetime(owner);
	check_special_ranges();
	CHECK_EQ(cuCtxDestroy(owner), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	return (t_done("memory_ranges_test"));
}
