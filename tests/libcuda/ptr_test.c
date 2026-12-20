/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptr_test.c - the questions about a pointer, the registered host memory
 * and the copies and the fills on a stream, on the fake backend: the
 * contract of each call and every error path of it.
 *
 * Usage: ptr_test preinit | main
 * "preinit" runs in a process of its own: it needs a library that was never
 * initialized.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_sync_internal.h"
#include "cuda_vmm_internal.h"
#include "stream_waiter.h"
#include "t.h"

/* The size of the memory of the tests, and a pointer into it. */
#define BYTES		4096
#define INSIDE		100
#define PATTERN		0x6b
#define FILL32		0x01020304U
/* A pointer no allocation holds, and a handle no stream is. */
#define BOGUS_ADDRESS	((CUdeviceptr)0x1000)
#define BOGUS_STREAM	((CUstream)(void *)(uintptr_t)0x1000)

static CUcontext ctx, ctx2;

/* The six calls on a stream, with one device address and one stream, and the
 * answer every one of them must give. */
static void
async_calls(CUdeviceptr device, CUstream stream, CUresult want)
{
	unsigned char byte = 0;

	CHECK_EQ(cuMemcpyHtoDAsync(device, &byte, 1, stream), want);
	CHECK_EQ(cuMemcpyDtoHAsync(&byte, device, 1, stream), want);
	CHECK_EQ(cuMemcpyDtoDAsync(device, device, 1, stream), want);
	CHECK_EQ(cuMemcpyAsync(device, device, 1, stream), want);
	CHECK_EQ(cuMemsetD8Async(device, 0, 1, stream), want);
	CHECK_EQ(cuMemsetD32Async(device, 0, 1, stream), want);
}

/* Every call with the library not ready (want, for all) or with no context
 * (the questions about a pointer need none, so they answer attr_want). */
static void
check_all_refuse(CUresult want, CUresult attr_want)
{
	unsigned char byte = 0;
	CUpointer_attribute attribute = CU_POINTER_ATTRIBUTE_MEMORY_TYPE;
	unsigned int memory_type = 0;
	void *data = &memory_type;

	CHECK_EQ(cuPointerGetAttribute(&memory_type, attribute, BOGUS_ADDRESS),
	    attr_want);
	CHECK_EQ(cuPointerGetAttributes(1, &attribute, &data, BOGUS_ADDRESS),
	    attr_want);
	CHECK_EQ(cuMemHostRegister(&byte, 1, 0), want);
	CHECK_EQ(cuMemHostUnregister(&byte), want);
	async_calls(BOGUS_ADDRESS, NULL, want);
}

/* One attribute of a pointer, by the single call. */
static CUresult
one(CUpointer_attribute attribute, CUdeviceptr ptr, void *data)
{
	return (cuPointerGetAttribute(data, attribute, ptr));
}

static void
check_device_pointer(void)
{
	CUdeviceptr d = 0, back = 0;
	CUcontext owner = NULL;
	void *host = (void *)1;
	unsigned int type = 0, flags = 0;
	unsigned long long id = 0;
	size_t size = 0;
	int value = -1;

	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_CONTEXT, d + INSIDE, &owner),
	    CUDA_SUCCESS);
	CHECK(owner == ctx);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE, d + INSIDE, &type),
	    CUDA_SUCCESS);
	CHECK_EQ(type, CU_MEMORYTYPE_DEVICE);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_DEVICE_POINTER, d + INSIDE, &back),
	    CUDA_SUCCESS);
	CHECK_EQ(back, d + INSIDE);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_HOST_POINTER, d + INSIDE, &host),
	    CUDA_SUCCESS);
	CHECK(host == NULL);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_BUFFER_ID, d + INSIDE, &id),
	    CUDA_SUCCESS);
	CHECK_EQ(id, d);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_DEVICE_ORDINAL, d, &value),
	    CUDA_SUCCESS);
	CHECK_EQ(value, 0);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_RANGE_START_ADDR, d + INSIDE, &back),
	    CUDA_SUCCESS);
	CHECK_EQ(back, d);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_RANGE_SIZE, d + INSIDE, &size),
	    CUDA_SUCCESS);
	CHECK_EQ(size, BYTES);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MAPPING_SIZE, d, &size), CUDA_SUCCESS);
	CHECK_EQ(size, BYTES);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MAPPING_BASE_ADDR, d + INSIDE, &back),
	    CUDA_SUCCESS);
	CHECK_EQ(back, d);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MAPPED, d, &value), CUDA_SUCCESS);
	CHECK_EQ(value, 1);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_IS_MANAGED, d, &value), CUDA_SUCCESS);
	CHECK_EQ(value, 0);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_SYNC_MEMOPS, d, &value), CUDA_SUCCESS);
	CHECK_EQ(value, 0);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_IS_LEGACY_CUDA_IPC_CAPABLE, d, &value),
	    CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_IS_GPU_DIRECT_RDMA_CAPABLE, d, &value),
	    CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_ACCESS_FLAGS, d, &flags), CUDA_SUCCESS);
	CHECK_EQ(flags, CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	/* The memory of another context names its owner. */
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_CONTEXT, d, &owner), CUDA_SUCCESS);
	CHECK(owner == ctx);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE, d, &type),
	    CUDA_ERROR_INVALID_VALUE);
}

static void
check_attribute_errors(void)
{
	CUdeviceptr d = 0;
	unsigned int type = 0;
	int value = 0;

	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuPointerGetAttribute(NULL, CU_POINTER_ATTRIBUTE_MEMORY_TYPE, d),
	    CUDA_ERROR_INVALID_VALUE);
	/* A pointer that no allocation holds: the byte past the end, the
	 * byte before it, an address of nothing. */
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE, d + BYTES, &type),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "no allocation") != NULL);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE, d - 1, &type),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE, BOGUS_ADDRESS, &type),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE, 0, &type),
	    CUDA_ERROR_INVALID_VALUE);
	/* Attributes the library has nothing behind: refused with a reason;
	 * numbers that are no attribute are an invalid value. */
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_P2P_TOKENS, d, &value),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "not implemented") != NULL);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_ALLOWED_HANDLE_TYPES, d, &value),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMPOOL_HANDLE, d, &value),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_BLOCK_ID, d, &value),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(one((CUpointer_attribute)0, d, &value), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(one((CUpointer_attribute)21, d, &value),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(one((CUpointer_attribute)-1, d, &value),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
}

static void
check_attributes_list(void)
{
	CUpointer_attribute list[3] = { CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
	    CU_POINTER_ATTRIBUTE_RANGE_SIZE, CU_POINTER_ATTRIBUTE_DEVICE_ORDINAL };
	CUpointer_attribute mixed[3] = { CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
	    CU_POINTER_ATTRIBUTE_P2P_TOKENS, CU_POINTER_ATTRIBUTE_RANGE_SIZE };
	unsigned int type = 0;
	size_t size = 0;
	int ordinal = -1;
	size_t second = 0;
	void *out[3] = { &type, &size, &ordinal };
	void *out_mixed[3] = { &type, &size, &second };
	void *with_null[3] = { &type, NULL, &ordinal };
	CUdeviceptr d = 0;

	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuPointerGetAttributes(3, list, out, d + INSIDE), CUDA_SUCCESS);
	CHECK_EQ(type, CU_MEMORYTYPE_DEVICE);
	CHECK_EQ(size, BYTES);
	CHECK_EQ(ordinal, 0);
	CHECK_EQ(cuPointerGetAttributes(0, list, out, d), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuPointerGetAttributes(3, NULL, out, d), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuPointerGetAttributes(3, list, NULL, d), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuPointerGetAttributes(3, list, out, BOGUS_ADDRESS),
	    CUDA_ERROR_INVALID_VALUE);
	/* The first failure is the result, and the others are answered. */
	type = 0;
	size = 0;
	CHECK_EQ(cuPointerGetAttributes(3, mixed, out_mixed, d),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(type, CU_MEMORYTYPE_DEVICE);
	CHECK_EQ(second, BYTES);
	ordinal = -1;
	{
		CUpointer_attribute two[2] = { (CUpointer_attribute)0,
		    CU_POINTER_ATTRIBUTE_P2P_TOKENS };
		void *two_out[2] = { &type, &type };

		CHECK_EQ(cuPointerGetAttributes(2, two, two_out, d),
		    CUDA_ERROR_INVALID_VALUE);
		CHECK(strstr(cudaNativeFailureReason(),
		    "CUpointer_attribute values") != NULL);
	}
	CHECK_EQ(cuPointerGetAttributes(3, list, with_null, d),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(type, CU_MEMORYTYPE_DEVICE);
	CHECK_EQ(ordinal, 0);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
}

static void
check_host_pointer(void)
{
	CUdeviceptr dev = 0, back = 0;
	void *p = NULL, *host = NULL;
	unsigned int type = 0;

	CHECK_EQ(cuMemHostAlloc(&p, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
	    (CUdeviceptr)(uintptr_t)p + INSIDE, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_MEMORYTYPE_HOST);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_HOST_POINTER,
	    (CUdeviceptr)(uintptr_t)p + INSIDE, &host), CUDA_SUCCESS);
	CHECK(host == (char *)p + INSIDE);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_DEVICE_POINTER,
	    (CUdeviceptr)(uintptr_t)p + INSIDE, &dev), CUDA_SUCCESS);
	CHECK(dev != 0);
	/* The device address of the same bytes names them as well. */
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_HOST_POINTER, dev, &host), CUDA_SUCCESS);
	CHECK(host == (char *)p + INSIDE);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_RANGE_START_ADDR, dev, &back),
	    CUDA_SUCCESS);
	CHECK_EQ(back, dev - INSIDE);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_RANGE_START_ADDR,
	    (CUdeviceptr)(uintptr_t)p + INSIDE, &back), CUDA_SUCCESS);
	CHECK_EQ(back, (CUdeviceptr)(uintptr_t)p);
	{
		unsigned long long by_host = 1, by_device = 2;

		CHECK_EQ(one(CU_POINTER_ATTRIBUTE_BUFFER_ID,
		    (CUdeviceptr)(uintptr_t)p + INSIDE, &by_host), CUDA_SUCCESS);
		CHECK_EQ(one(CU_POINTER_ATTRIBUTE_BUFFER_ID, dev, &by_device),
		    CUDA_SUCCESS);
		CHECK_EQ(by_host, by_device);
	}
	CHECK_EQ(cuMemFreeHost(p), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE, (CUdeviceptr)(uintptr_t)p,
	    &type), CUDA_ERROR_INVALID_VALUE);
}

static void
check_mapping_pointer(void)
{
	CUmemAllocationProp prop;
	CUmemAccessDesc desc;
	CUmemGenericAllocationHandle h = 0;
	CUdeviceptr r = 0, back = 0;
	unsigned int access = 99;
	size_t gran = 0, size = 0;

	memset(&prop, 0, sizeof(prop));
	prop.type = CU_MEM_ALLOCATION_TYPE_PINNED;
	prop.location.type = CU_MEM_LOCATION_TYPE_DEVICE;
	memset(&desc, 0, sizeof(desc));
	desc.location = prop.location;
	desc.flags = CU_MEM_ACCESS_FLAGS_PROT_READ;
	CHECK_EQ(cuMemGetAllocationGranularity(&gran, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressReserve(&r, 2 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemCreate(&h, gran, &prop, 0), CUDA_SUCCESS);
	/* A range with nothing mapped is no allocation. */
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_ACCESS_FLAGS, r, &access),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemMap(r + gran, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_ACCESS_FLAGS, r + gran + 8, &access),
	    CUDA_SUCCESS);
	CHECK_EQ(access, CU_MEM_ACCESS_FLAGS_PROT_NONE);
	CHECK_EQ(cuMemSetAccess(r + gran, gran, &desc, 1), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_ACCESS_FLAGS, r + gran + 8, &access),
	    CUDA_SUCCESS);
	CHECK_EQ(access, CU_MEM_ACCESS_FLAGS_PROT_READ);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MAPPING_BASE_ADDR, r + gran + 8, &back),
	    CUDA_SUCCESS);
	CHECK_EQ(back, r + gran);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MAPPING_SIZE, r + gran + 8, &size),
	    CUDA_SUCCESS);
	CHECK_EQ(size, gran);
	CHECK_EQ(cuMemUnmap(r + gran, gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(r, 2 * gran), CUDA_SUCCESS);
}

static void
check_register_arguments(void)
{
	unsigned char buffer[BYTES], *heap = malloc(BYTES);
	void *p = NULL;

	CHECK_EQ(cuMemHostRegister(NULL, BYTES, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(buffer, 0, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(buffer, (size_t)-1, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(buffer, BYTES, 0x80),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(buffer, BYTES, CU_MEMHOSTREGISTER_DEVICEMAP),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "DEVICEMAP") != NULL);
	CHECK_EQ(cuMemHostRegister(buffer, BYTES, CU_MEMHOSTREGISTER_IOMEMORY),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemHostUnregister(NULL), CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(cuMemHostUnregister(buffer),
	    CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED, 712);
	CHECK_EQ(CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED, 713);
	/* Overlap: with registered memory, with memory of cuMemHostAlloc. */
	CHECK_EQ(cuMemHostRegister(heap, BYTES, CU_MEMHOSTREGISTER_PORTABLE |
	    CU_MEMHOSTREGISTER_READ_ONLY), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostRegister(heap, BYTES, 0),
	    CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
	CHECK_EQ(cuMemHostRegister(heap + BYTES - 1, 1, 0),
	    CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
	CHECK_EQ(cuMemHostRegister(heap + 1, 1, 0),
	    CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
	/* The address must be the one of the registration. */
	CHECK_EQ(cuMemHostUnregister(heap + 1),
	    CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(cuMemHostAlloc(&p, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostRegister(p, BYTES, 0),
	    CUDA_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
	CHECK_EQ(cuMemHostUnregister(p), CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemFreeHost") != NULL);
	CHECK_EQ(cuMemFreeHost(p), CUDA_SUCCESS);
	/* The memory is the caller's: a free of it is refused. */
	CHECK_EQ(cuMemFreeHost(heap), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemHostUnregister") != NULL);
	CHECK_EQ(cuMemHostUnregister(heap), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(heap), CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(cuMemHostRegister(heap, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(heap), CUDA_SUCCESS);
	free(heap);
}

/* Registered and never unregistered: it goes with the context. */
static unsigned char leftover[BYTES];

static void
check_register_use(void)
{
	unsigned char *heap = malloc(BYTES), *back = malloc(BYTES);
	CUdeviceptr d = 0, host_as_device = 0;
	CUcontext owner = NULL;
	unsigned int type = 0;
	void *host = NULL;

	memset(heap, PATTERN, BYTES);
	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostRegister(heap, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(d, heap, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(back, d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(memcmp(heap, back, BYTES), 0);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
	    (CUdeviceptr)(uintptr_t)heap + INSIDE, &type), CUDA_SUCCESS);
	CHECK_EQ(type, CU_MEMORYTYPE_HOST);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_HOST_POINTER,
	    (CUdeviceptr)(uintptr_t)heap + INSIDE, &host), CUDA_SUCCESS);
	CHECK(host == heap + INSIDE);
	/* No device address: the memory is not mapped for the device. */
	host_as_device = 1;
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_DEVICE_POINTER,
	    (CUdeviceptr)(uintptr_t)heap, &host_as_device), CUDA_SUCCESS);
	CHECK_EQ(host_as_device, 0);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_CONTEXT, (CUdeviceptr)(uintptr_t)heap,
	    &owner), CUDA_SUCCESS);
	CHECK(owner == ctx);
	/* The device has it neither mapped nor open. */
	{
		int mapped = -1;
		unsigned int access = 99;

		CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MAPPED,
		    (CUdeviceptr)(uintptr_t)heap, &mapped), CUDA_SUCCESS);
		CHECK_EQ(mapped, 0);
		CHECK_EQ(one(CU_POINTER_ATTRIBUTE_ACCESS_FLAGS,
		    (CUdeviceptr)(uintptr_t)heap, &access), CUDA_SUCCESS);
		CHECK_EQ(access, CU_MEM_ACCESS_FLAGS_PROT_NONE);
	}
	/* Registered memory holds no device address: the address 0 and the
	 * small addresses are still nothing. */
	CHECK_EQ(cuMemFree(0), CUDA_ERROR_INVALID_VALUE);
	CHECK(cuda_registry_take(0) == NULL);
	CHECK_EQ(cuMemcpyDtoH(back, 0, 1), CUDA_ERROR_INVALID_VALUE);
	/* A copy from the registered range holds it, and may not run past it. */
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back,
	    (CUdeviceptr)(uintptr_t)heap, BYTES, NULL), CUDA_SUCCESS);
	CHECK_EQ(memcmp(heap, back, BYTES), 0);
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back,
	    (CUdeviceptr)(uintptr_t)heap, BYTES + 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "past the end") != NULL);
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)heap + 8,
	    (CUdeviceptr)(uintptr_t)back, BYTES, NULL), CUDA_ERROR_INVALID_VALUE);
	/* A count of nothing is nothing, whatever the addresses. */
	CHECK_EQ(cuMemcpyAsync(BOGUS_ADDRESS, BOGUS_ADDRESS + 8, 0, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(back, INSIDE, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostUnregister(heap), CUDA_SUCCESS);
	CHECK_EQ(one(CU_POINTER_ATTRIBUTE_MEMORY_TYPE,
	    (CUdeviceptr)(uintptr_t)heap, &type), CUDA_ERROR_INVALID_VALUE);
	/* A registration the context takes with it when it goes. */
	CHECK_EQ(cuMemHostRegister(leftover, sizeof(leftover), 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	free(back);
	free(heap);
}

/* Threads that register one range at once: one of them wins. */
#define REGISTER_THREADS 4
static unsigned char contended[BYTES];
static int register_wins[REGISTER_THREADS];
static pthread_barrier_t register_start;

static void *
register_main(void *argument)
{
	int *win = argument;

	(void)cuCtxSetCurrent(ctx);
	(void)pthread_barrier_wait(&register_start);
	*win = cuMemHostRegister(contended, sizeof(contended), 0) == CUDA_SUCCESS;
	return (NULL);
}

static void
check_register_threads(void)
{
	pthread_t threads[REGISTER_THREADS];
	int i, wins = 0;

	CHECK_EQ(pthread_barrier_init(&register_start, NULL, REGISTER_THREADS), 0);
	for (i = 0; i < REGISTER_THREADS; i++)
		CHECK_EQ(pthread_create(&threads[i], NULL, register_main,
		    &register_wins[i]), 0);
	for (i = 0; i < REGISTER_THREADS; i++) {
		CHECK_EQ(pthread_join(threads[i], NULL), 0);
		wins += register_wins[i];
	}
	CHECK_EQ(wins, 1);
	CHECK_EQ(cuMemHostUnregister(contended), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostUnregister(contended),
	    CUDA_ERROR_HOST_MEMORY_NOT_REGISTERED);
	CHECK_EQ(pthread_barrier_destroy(&register_start), 0);
}

/* The memory the waiter copies, on the stream it names. */
static CUdeviceptr waiter_device;
static unsigned char waiter_byte;

static int
call_copy_async(struct waiter *w)
{
	return ((int)cuMemcpyHtoDAsync(waiter_device, &waiter_byte, 1, w->stream));
}

static void
check_async_arguments(void)
{
	CUdeviceptr d = 0;
	CUstream dead = NULL, other = NULL;
	unsigned char byte = PATTERN;

	CHECK_EQ(cuMemAlloc(&d, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&other, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&dead, 0), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(dead), CUDA_SUCCESS);
	async_calls(d, dead, CUDA_ERROR_INVALID_HANDLE);
	async_calls(d, BOGUS_STREAM, CUDA_ERROR_INVALID_HANDLE);
	CHECK_EQ(cuMemcpyHtoDAsync(d, &byte, 1, other), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemsetD8Async(d, 0, 1, other), CUDA_ERROR_INVALID_CONTEXT);
	/* The arguments of the call without a stream are the ones of the
	 * call with one. */
	CHECK_EQ(cuMemcpyHtoDAsync(d, NULL, 1, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoHAsync(NULL, d, 1, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyHtoDAsync(BOGUS_ADDRESS, &byte, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoHAsync(&byte, BOGUS_ADDRESS, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoDAsync(d, BOGUS_ADDRESS, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoDAsync(d, d + BYTES - 1, 2, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD8Async(BOGUS_ADDRESS, 0, 1, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD8Async(d, 0, BYTES + 1, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD32Async(d, 0, BYTES, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAsync(BOGUS_ADDRESS, (CUdeviceptr)(uintptr_t)&byte, 1,
	    NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemHostRegister") != NULL);
	CHECK_EQ(cuMemcpyAsync(0, d, 1, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyAsync(d, 0, 1, NULL), CUDA_ERROR_INVALID_VALUE);
	/* A count of nothing is nothing. */
	CHECK_EQ(cuMemcpyHtoDAsync(d, &byte, 0, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8Async(d, 0, 0, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	/* A freed device address names nothing: no copy. */
	CHECK_EQ(cuMemcpyAsync(d, d, 1, NULL), CUDA_ERROR_INVALID_VALUE);
}

static void
check_async_data(void)
{
	unsigned char *host = malloc(BYTES), *back = malloc(BYTES);
	unsigned char *other = malloc(BYTES);
	CUdeviceptr a = 0, b = 0;
	CUstream s = NULL;
	unsigned int word = 0;

	memset(host, PATTERN, BYTES);
	memset(other, 0, BYTES);
	CHECK_EQ(cuMemAlloc(&a, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&b, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoDAsync(a, host, BYTES, s), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoDAsync(b, a, BYTES, s), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoHAsync(back, b, BYTES, s), CUDA_SUCCESS);
	CHECK_EQ(memcmp(host, back, BYTES), 0);
	CHECK_EQ(cuMemsetD8Async(a, 0, BYTES, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(back, a, BYTES), CUDA_SUCCESS);
	CHECK_EQ(memcmp(other, back, BYTES), 0);
	CHECK_EQ(cuMemsetD32Async(a, FILL32, BYTES / sizeof(word), s),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&word, a + 8, sizeof(word)), CUDA_SUCCESS);
	CHECK_EQ(word, FILL32);
	/* The generic copy takes the direction from the addresses. */
	CHECK_EQ(cuMemcpyAsync(a, (CUdeviceptr)(uintptr_t)host, BYTES, s),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back, a, BYTES, s),
	    CUDA_SUCCESS);
	CHECK_EQ(memcmp(host, back, BYTES), 0);
	CHECK_EQ(cuMemcpyAsync(b, a, BYTES, NULL), CUDA_SUCCESS);
	memset(back, 0, BYTES);
	/* Two addresses of the program's own are no copy of the library's; one
	 * of them registered is. */
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back,
	    (CUdeviceptr)(uintptr_t)host, BYTES, s), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostRegister(host, BYTES, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyAsync((CUdeviceptr)(uintptr_t)back,
	    (CUdeviceptr)(uintptr_t)host, BYTES, s), CUDA_SUCCESS);
	CHECK_EQ(memcmp(host, back, BYTES), 0);
	CHECK_EQ(cuMemHostUnregister(host), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(a), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(b), CUDA_SUCCESS);
	free(other);
	free(back);
	free(host);
}

/* A copy on a stream waits for the work queued on the stream before it. */
static void
check_async_order(void)
{
	struct waiter w = { .context = ctx };
	CUstream s = NULL;
	CUevent e = NULL;
	unsigned char byte = 0;

	CHECK_EQ(cuMemAlloc(&waiter_device, BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	CHECK_EQ(cuEventCreate(&e, 0), CUDA_SUCCESS);
	waiter_byte = PATTERN;
	cuda_fake_sync_hold(1);
	CHECK_EQ(cuEventRecord(e, NULL), CUDA_SUCCESS);
	cuda_fake_sync_hold(0);
	CHECK_EQ(cuStreamWaitEvent(s, e, 0), CUDA_SUCCESS);
	w.stream = s;
	waiter_start(&w, call_copy_async);
	settle();
	CHECK_EQ(waiter_through(&w), 0);
	CHECK_EQ(cuMemcpyDtoH(&byte, waiter_device, 1), CUDA_SUCCESS);
	CHECK_EQ(byte, 0);
	cuda_fake_sync_release();
	waiter_join(&w);
	CHECK_EQ(w.result, CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&byte, waiter_device, 1), CUDA_SUCCESS);
	CHECK_EQ(byte, PATTERN);
	CHECK_EQ(cuEventDestroy(e), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(waiter_device), CUDA_SUCCESS);
}

static int
mode_preinit(void)
{
	check_all_refuse(CUDA_ERROR_NOT_INITIALIZED, CUDA_ERROR_NOT_INITIALIZED);
	return (t_done("ptr_test preinit"));
}

static int
mode_main(void)
{
	CUcontext made[2];

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&made[0], 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&made[1], 0, 0), CUDA_SUCCESS);
	/* Restore the first binding before testing an empty stack. */
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	ctx = made[0];
	ctx2 = made[1];
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	check_all_refuse(CUDA_ERROR_INVALID_CONTEXT, CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	check_device_pointer();
	check_attribute_errors();
	check_attributes_list();
	check_host_pointer();
	check_mapping_pointer();
	check_register_arguments();
	check_register_use();
	check_register_threads();
	check_async_arguments();
	check_async_data();
	check_async_order();
	CHECK_EQ(cuda_fake_sync_live(), 0);
	CHECK_EQ(cuCtxDestroy(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("ptr_test"));
}

int
main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "preinit") == 0)
		return (mode_preinit());
	if (argc >= 2 && strcmp(argv[1], "main") == 0)
		return (mode_main());
	fprintf(stderr, "usage: ptr_test preinit|main\n");
	return (2);
}
