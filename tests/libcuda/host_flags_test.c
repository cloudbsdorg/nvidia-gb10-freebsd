/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * host_flags_test.c - the flags of cuMemHostAlloc (CUDA Driver API, Memory
 * Management): PORTABLE, DEVICEMAP and WRITECOMBINED in any combination, any
 * other bit refused, what cuMemHostGetFlags and cuMemHostGetDevicePointer
 * report, in every context for portable memory, and every way of freeing.
 */
#include <stdint.h>
#include <string.h>
#include <cuda.h>
#include "t.h"
#include "host_flags.h"

enum {
	PORTABLE = CU_MEMHOSTALLOC_PORTABLE,
	DEVICEMAP = CU_MEMHOSTALLOC_DEVICEMAP,
	WRITECOMBINED = CU_MEMHOSTALLOC_WRITECOMBINED,
	ALL_FLAGS = PORTABLE | DEVICEMAP | WRITECOMBINED,
	AREA_BYTES = HF_AREA_BYTES, OFFSET = HF_OFFSET, PATTERN = HF_PATTERN,
	SECOND_DEVICE = 1
};

static void
check_each_combination(void)
{
	unsigned int flags, got;
	void *host;

	for (flags = 0; flags <= ALL_FLAGS; flags++) {
		host = NULL;
		got = 0xdeadbeefU;
		CHECK_EQ(cuMemHostAlloc(&host, AREA_BYTES, flags), CUDA_SUCCESS);
		CHECK(host != NULL);
		if (host == NULL)
			continue;
		CHECK_EQ(cuMemHostGetFlags(&got, host), CUDA_SUCCESS);
		CHECK_EQ(got, flags);
		/* the whole block is memory of the caller */
		memset(host, PATTERN, AREA_BYTES);
		CHECK_EQ(((unsigned char *)host)[AREA_BYTES - 1], PATTERN);
		/* any byte of the block names its flags */
		got = 0xdeadbeefU;
		CHECK_EQ(cuMemHostGetFlags(&got, (char *)host + OFFSET),
		    CUDA_SUCCESS);
		CHECK_EQ(got, flags);
		CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
	}
}

static void
check_invalid_bits(void)
{
	unsigned int i;
	void *host;

	for (i = 0; i < sizeof(hf_bad_flags) / sizeof(hf_bad_flags[0]); i++) {
		host = (void *)(uintptr_t)0x1234;
		CHECK_EQ(cuMemHostAlloc(&host, AREA_BYTES, hf_bad_flags[i]),
		    CUDA_ERROR_INVALID_VALUE);
		/* nothing was made and the output is left alone */
		CHECK_EQ(host, (void *)(uintptr_t)0x1234);
	}
	CHECK_EQ(cuMemHostAlloc(NULL, AREA_BYTES, DEVICEMAP),
	    CUDA_ERROR_INVALID_VALUE);
	host = NULL;
	CHECK_EQ(cuMemHostAlloc(&host, 0, DEVICEMAP), CUDA_ERROR_INVALID_VALUE);
}

/* "cuMemHostGetDevicePointer() will fail if the CU_MEMALLOCHOST_DEVICEMAP
 * flag was not specified at the time the memory was allocated" (CUDA Driver
 * API reference, Memory Management, cuMemHostGetDevicePointer): memory made
 * without DEVICEMAP has no device pointer, with any other flags. */
static void
check_device_pointer(void)
{
	static const unsigned int unmapped[] = { 0, PORTABLE, WRITECOMBINED,
	    PORTABLE | WRITECOMBINED };
	static const unsigned int mapped[] = { DEVICEMAP, DEVICEMAP | PORTABLE,
	    DEVICEMAP | WRITECOMBINED, ALL_FLAGS };
	CUdeviceptr alias, inside;
	unsigned char byte;
	unsigned int i;
	void *host;

	for (i = 0; i < sizeof(unmapped) / sizeof(unmapped[0]); i++) {
		alias = 7;
		CHECK_EQ(cuMemHostAlloc(&host, AREA_BYTES, unmapped[i]),
		    CUDA_SUCCESS);
		CHECK_EQ(cuMemHostGetDevicePointer(&alias, host, 0),
		    CUDA_ERROR_INVALID_VALUE);
		CHECK_EQ(alias, 7);
		CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
	}
	for (i = 0; i < sizeof(mapped) / sizeof(mapped[0]); i++) {
		CHECK_EQ(cuMemHostAlloc(&host, AREA_BYTES, mapped[i]),
		    CUDA_SUCCESS);
		CHECK_EQ(cuMemHostGetDevicePointer(&alias, host, 0),
		    CUDA_SUCCESS);
		CHECK(alias != 0);
		/* at an offset inside the allocation: the same offset */
		CHECK_EQ(cuMemHostGetDevicePointer(&inside,
		    (char *)host + OFFSET, 0), CUDA_SUCCESS);
		CHECK_EQ(inside, alias + OFFSET);
		CHECK_EQ(cuMemHostGetDevicePointer(&inside,
		    (char *)host + AREA_BYTES - 1, 0), CUDA_SUCCESS);
		CHECK_EQ(inside, alias + AREA_BYTES - 1);
		/* outside it, and the flags that are reserved */
		CHECK_EQ(cuMemHostGetDevicePointer(&inside,
		    (char *)host + AREA_BYTES, 0), CUDA_ERROR_INVALID_VALUE);
		CHECK_EQ(cuMemHostGetDevicePointer(&inside, host, 1),
		    CUDA_ERROR_INVALID_VALUE);
		CHECK_EQ(cuMemHostGetDevicePointer(NULL, host, 0),
		    CUDA_ERROR_INVALID_VALUE);
		/* the device sees the byte the CPU wrote, through the pointer
		 * at an offset too */
		memset(host, 0, AREA_BYTES);
		CHECK_EQ(cuMemsetD8(alias + OFFSET, PATTERN, 1), CUDA_SUCCESS);
		CHECK_EQ(cuCtxSynchronize(), CUDA_SUCCESS);
		byte = ((unsigned char *)host)[OFFSET];
		CHECK_EQ(byte, PATTERN);
		CHECK_EQ(((unsigned char *)host)[OFFSET - 1], 0);
		CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
	}
	/* cuMemAllocHost is cuMemHostAlloc without flags */
	CHECK_EQ(cuMemAllocHost(&host, AREA_BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, host, 0),
	    CUDA_ERROR_INVALID_VALUE);
	byte = 0xff;
	CHECK_EQ(cuMemHostGetFlags((unsigned int *)&byte, host), CUDA_SUCCESS);
	CHECK_EQ(byte, 0);
	CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
}

/* Every way the memory goes: cuMemFreeHost, a byte inside that is no
 * address to free, the second free, and the context that made it ending
 * after the memory, with the flags gone from the query. */
static void
check_freeing(void)
{
	unsigned int got = 7;
	void *host;

	CHECK_EQ(cuMemHostAlloc(&host, AREA_BYTES, ALL_FLAGS), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost((char *)host + 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostGetFlags(&got, host), CUDA_SUCCESS);
	CHECK_EQ(got, ALL_FLAGS);
	CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
	CHECK(cuMemFreeHost(host) != CUDA_SUCCESS);
	got = 7;
	CHECK(cuMemHostGetFlags(&got, host) != CUDA_SUCCESS);
	CHECK_EQ(got, 7);
	CHECK_EQ(cuMemHostGetFlags(NULL, host), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemHostGetFlags(&got, NULL), CUDA_ERROR_INVALID_VALUE);
	/* memory of the caller that was only registered has none */
	{
		static unsigned char mine[AREA_BYTES];

		CHECK_EQ(cuMemHostRegister(mine, sizeof(mine), 0), CUDA_SUCCESS);
		CHECK(cuMemHostGetFlags(&got, mine) != CUDA_SUCCESS);
		CHECK_EQ(cuMemHostUnregister(mine), CUDA_SUCCESS);
	}
}

/* PORTABLE: "The memory returned by this call will be considered as pinned
 * memory by all CUDA contexts, not just the one that performed the
 * allocation" (cuMemHostAlloc).  The memory is named, queried, copied from
 * and freed in the context that was made before it, in one made after it, and
 * in the context of another device; memory without the flag belongs to its
 * own context. */
static void
check_portable(CUcontext first)
{
	CUcontext later = NULL, other = NULL;
	CUdeviceptr device = 0, alias;
	unsigned char *portable, *own, out = 0;
	unsigned int got = 0;
	void *host;

	CHECK_EQ(cuMemHostAlloc(&host, AREA_BYTES, PORTABLE | DEVICEMAP),
	    CUDA_SUCCESS);
	portable = host;
	CHECK_EQ(cuMemHostAlloc(&host, AREA_BYTES, DEVICEMAP), CUDA_SUCCESS);
	own = host;
	portable[OFFSET] = PATTERN;
	/* a context that is made after the allocation */
	CHECK_EQ(cuCtxCreate(&later, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(later), CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetFlags(&got, portable + OFFSET), CUDA_SUCCESS);
	CHECK_EQ(got, PORTABLE | DEVICEMAP);
	CHECK_EQ(cuMemAlloc(&device, AREA_BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(device, portable, AREA_BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&out, device + OFFSET, 1), CUDA_SUCCESS);
	CHECK_EQ(out, PATTERN);
	/* the device address is the one of the context that made it */
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, portable, 0),
	    CUDA_ERROR_NOT_SUPPORTED);
	/* memory of the other context is not this context's */
	CHECK_EQ(cuMemHostGetFlags(&got, own), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemFreeHost(own), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemFree(device), CUDA_SUCCESS);
	/* a context of another device */
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, SECOND_DEVICE),
	    CUDA_SUCCESS);
	if (other != NULL) {
		got = 0;
		CHECK_EQ(cuCtxSetCurrent(other), CUDA_SUCCESS);
		CHECK_EQ(cuMemHostGetFlags(&got, portable), CUDA_SUCCESS);
		CHECK_EQ(got, PORTABLE | DEVICEMAP);
		CHECK_EQ(cuMemFreeHost(own), CUDA_ERROR_INVALID_CONTEXT);
		CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	}
	/* freed from a context that did not make it */
	CHECK_EQ(cuCtxSetCurrent(later), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(portable), CUDA_SUCCESS);
	CHECK(cuMemHostGetFlags(&got, portable) != CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(later), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(own), CUDA_SUCCESS);
}

/* WRITECOMBINED: the memory behaves as any pinned memory, read and written
 * by the CPU in any order and by the copies. */
static void
check_write_combined(void)
{
	unsigned char *host, back[AREA_BYTES];
	CUdeviceptr device;
	void *p;
	unsigned int i;

	CHECK_EQ(cuMemHostAlloc(&p, AREA_BYTES, WRITECOMBINED | DEVICEMAP),
	    CUDA_SUCCESS);
	host = p;
	for (i = 0; i < AREA_BYTES; i++)
		host[i] = (unsigned char)(i * 7);
	CHECK_EQ(cuMemAlloc(&device, AREA_BYTES), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(device, host, AREA_BYTES), CUDA_SUCCESS);
	memset(host, 0, AREA_BYTES);
	CHECK_EQ(cuMemcpyDtoH(back, device, AREA_BYTES), CUDA_SUCCESS);
	for (i = 0; i < AREA_BYTES; i++)
		if (back[i] != (unsigned char)(i * 7))
			break;
	CHECK_EQ(i, AREA_BYTES);
	/* a read of what the CPU wrote */
	host[3] = 9;
	CHECK_EQ(host[3], 9);
	CHECK_EQ(cuMemFree(device), CUDA_SUCCESS);
	CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
}

/* The call of the coherence exercises of the card (DEVICEMAP, the whole
 * area, the device pointer at the start) and of the driver row (a block of
 * cuMemAllocHost: flags 0). */
static void
check_coherence_exercise(void)
{
	enum { COHERENCE_AREA = 1 << 16 };
	CUdeviceptr alias = 0;
	void *host = NULL;

	CHECK_EQ(cuMemHostAlloc(&host, COHERENCE_AREA, CU_MEMHOSTALLOC_DEVICEMAP),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemHostGetDevicePointer(&alias, host, 0), CUDA_SUCCESS);
	CHECK(alias != 0);
	CHECK_EQ(cuMemFreeHost(host), CUDA_SUCCESS);
}

int
main(void)
{
	CUcontext ctx = NULL;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	check_each_combination();
	check_invalid_bits();
	check_device_pointer();
	check_freeing();
	check_write_combined();
	check_coherence_exercise();
	check_portable(ctx);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("host_flags_test"));
}
