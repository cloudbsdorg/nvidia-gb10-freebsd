/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * vmm_test.c - the virtual memory management calls of libcuda on the fake
 * backend: the contract of each call and every error path of it.  The
 * provider calls of the nvrm backend are in vmm_nvrm_test.c.  The mapping
 * with its access and the data of a mapping are in vmm_map_test.c and
 * vmm_data_test.c; both files are part of this translation unit, which
 * includes them after the fixtures they share with it, so their checks count
 * in the summary of the run.
 *
 * Usage: vmm_test preinit | main
 * "preinit" runs in a process of its own: it needs a library that was never
 * initialized.  "main" needs CUDA_NATIVE_FAKE_PROFILE=gb206,gb10: two
 * devices, so that the location of another device can be refused.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_vmm_internal.h"
#include "t.h"

/* An address and a handle that name nothing the library made. */
#define BOGUS_ADDRESS	((CUdeviceptr)0x1000)
#define BOGUS_HANDLE	((CUmemGenericAllocationHandle)7)
/* A pattern byte of the data tests, and the unit of its offset. */
#define PATTERN		0x5a

static CUcontext ctx, ctx2;
static size_t gran;

static CUmemAllocationProp
prop_make(int device)
{
	CUmemAllocationProp prop;

	memset(&prop, 0, sizeof(prop));
	prop.type = CU_MEM_ALLOCATION_TYPE_PINNED;
	prop.location.type = CU_MEM_LOCATION_TYPE_DEVICE;
	prop.location.id = device;
	return (prop);
}

static CUmemAccessDesc
access_make(CUmemAccess_flags flags)
{
	CUmemAccessDesc desc;

	memset(&desc, 0, sizeof(desc));
	desc.location.type = CU_MEM_LOCATION_TYPE_DEVICE;
	desc.flags = flags;
	return (desc);
}

static void
check_all_refuse(CUresult want)
{
	CUmemAllocationProp prop = prop_make(0);
	CUmemAccessDesc desc = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	CUmemGenericAllocationHandle handle = 0;
	CUdeviceptr ptr = 0;
	size_t out = 0;

	CHECK_EQ(cuMemGetAllocationGranularity(&out, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), want);
	CHECK_EQ(cuMemAddressReserve(&ptr, gran ? gran : 1, 0, 0, 0), want);
	CHECK_EQ(cuMemAddressFree(BOGUS_ADDRESS, 1), want);
	CHECK_EQ(cuMemCreate(&handle, gran ? gran : 1, &prop, 0), want);
	CHECK_EQ(cuMemMap(BOGUS_ADDRESS, 1, 0, BOGUS_HANDLE, 0), want);
	CHECK_EQ(cuMemUnmap(BOGUS_ADDRESS, 1), want);
	CHECK_EQ(cuMemSetAccess(BOGUS_ADDRESS, 1, &desc, 1), want);
}

static void
check_granularity(void)
{
	CUmemAllocationProp prop = prop_make(0), bad;
	size_t least = 0, best = 0;

	CHECK_EQ(cuMemGetAllocationGranularity(NULL, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemGetAllocationGranularity(&least, NULL,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &prop,
	    (CUmemAllocationGranularity_flags)7), CUDA_ERROR_INVALID_VALUE);
	bad = prop;
	bad.type = CU_MEM_ALLOCATION_TYPE_INVALID;
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_INVALID_VALUE);
	bad = prop;
	bad.requestedHandleTypes = CU_MEM_HANDLE_TYPE_POSIX_FILE_DESCRIPTOR;
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "CU_MEM_HANDLE_TYPE_NONE") != NULL);
	bad = prop;
	bad.allocFlags.compressionType = 1;
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_NOT_SUPPORTED);
	bad = prop;
	bad.allocFlags.usage = 1;
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_NOT_SUPPORTED);
	bad = prop;
	bad.location.type = CU_MEM_LOCATION_TYPE_INVALID;
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_INVALID_VALUE);
	bad.location.type = (CUmemLocationType)99;
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_INVALID_VALUE);
	bad.location.type = CU_MEM_LOCATION_TYPE_HOST;
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_NOT_SUPPORTED);
	bad = prop_make(99);
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_INVALID_DEVICE);
	bad = prop_make(-1);
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_INVALID_DEVICE);
	bad = prop_make(1);
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &bad,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemGetAllocationGranularity(&least, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAllocationGranularity(&best, &prop,
	    CU_MEM_ALLOC_GRANULARITY_RECOMMENDED), CUDA_SUCCESS);
	CHECK(least != 0 && (least & (least - 1)) == 0);
	CHECK(best >= least && best % least == 0);
	gran = least;
}

static void
check_reserve(void)
{
	CUdeviceptr a = 0, b = 0, c = 0;

	CHECK_EQ(cuMemAddressReserve(NULL, gran, 0, 0, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAddressReserve(&a, gran, 0, 0, 1),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAddressReserve(&a, 0, 0, 0, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAddressReserve(&a, gran + 1, 0, 0, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAddressReserve(&a, gran, 3 * gran, 0, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "power of two") != NULL);
	CHECK_EQ(a, 0);
	CHECK_EQ(cuMemAddressReserve(&a, 2 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK(a != 0 && a % gran == 0);
	CHECK_EQ(cuMemAddressReserve(&b, gran, 16 * gran, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(b % (16 * gran), 0);
	CHECK(b >= a + 2 * gran || b + gran <= a);
	/* The address asked for is a hint: another range is a success. */
	CHECK_EQ(cuMemAddressReserve(&c, gran, 0, BOGUS_ADDRESS, 0), CUDA_SUCCESS);
	CHECK(c != BOGUS_ADDRESS);
	CHECK_EQ(cuMemAddressFree(c, gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(b, gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(a, 2 * gran), CUDA_SUCCESS);
}

static void
check_free(void)
{
	CUdeviceptr a = 0;

	CHECK_EQ(cuMemAddressReserve(&a, 2 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(BOGUS_ADDRESS, gran), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "no reservation starts") != NULL);
	CHECK_EQ(cuMemAddressFree(a, gran), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "the size is not the size") != NULL);
	CHECK_EQ(cuMemAddressFree(a + gran, gran), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(a, 2 * gran), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(a, 2 * gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(a, 2 * gran), CUDA_ERROR_INVALID_VALUE);
}

static CUmemGenericAllocationHandle
memory_make(size_t bytes)
{
	CUmemAllocationProp prop = prop_make(0);
	CUmemGenericAllocationHandle handle = 0;

	CHECK_EQ(cuMemCreate(&handle, bytes, &prop, 0), CUDA_SUCCESS);
	return (handle);
}

static void
check_create(void)
{
	CUmemAllocationProp prop = prop_make(0), bad;
	CUmemGenericAllocationHandle a = 0, b = 0;
	unsigned reservations, physical, mappings;

	CHECK_EQ(cuMemCreate(NULL, gran, &prop, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemCreate(&a, gran, &prop, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemCreate(&a, gran, NULL, 0), CUDA_ERROR_INVALID_VALUE);
	bad = prop;
	bad.type = CU_MEM_ALLOCATION_TYPE_INVALID;
	CHECK_EQ(cuMemCreate(&a, gran, &bad, 0), CUDA_ERROR_INVALID_VALUE);
	bad = prop_make(1);
	CHECK_EQ(cuMemCreate(&a, gran, &bad, 0), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemCreate(&a, 0, &prop, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemCreate(&a, gran + 1, &prop, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(a, 0);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(physical, 0);
	a = memory_make(gran);
	b = memory_make(3 * gran);
	CHECK(a != 0 && b != 0 && a != b);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(physical, 2);
	CHECK_EQ(cuMemRelease(BOGUS_HANDLE), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRelease(0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRelease(a), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(a), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRelease(b), CUDA_SUCCESS);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(physical, 0);
}

/* A handle belongs to the process: a thread of another context releases it. */
static void
check_release_elsewhere(void)
{
	CUmemGenericAllocationHandle h = memory_make(gran);

	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(h), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
}

/* A provider with no virtual memory backend: every call that needs one is
 * refused with the reason, and the release has nothing to refuse. */
static void
check_no_backend(void)
{
	CUmemAllocationProp prop = prop_make(0);
	CUmemAccessDesc desc = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	CUmemGenericAllocationHandle handle = 0;
	CUdeviceptr ptr = 0;
	size_t out = 0;

	cuda_vmm_test_no_backend(1);
	CHECK_EQ(cuMemGetAllocationGranularity(&out, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "no virtual memory backend") != NULL);
	CHECK_EQ(cuMemAddressReserve(&ptr, gran, 0, 0, 0), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemAddressFree(BOGUS_ADDRESS, gran), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemCreate(&handle, gran, &prop, 0), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemMap(BOGUS_ADDRESS, gran, 0, BOGUS_HANDLE, 0),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemUnmap(BOGUS_ADDRESS, gran), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(cuMemSetAccess(BOGUS_ADDRESS, gran, &desc, 1),
	    CUDA_ERROR_NOT_SUPPORTED);
	cuda_vmm_test_no_backend(0);
	CHECK_EQ(cuMemAddressReserve(&ptr, gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(ptr, gran), CUDA_SUCCESS);
}

/* The bytes of a range of the device, read back. */
static int
bytes_are(CUdeviceptr at, size_t n, unsigned char value)
{
	unsigned char *buffer = malloc(n);
	size_t i;
	int same = 1;

	if (buffer == NULL || cuMemcpyDtoH(buffer, at, n) != CUDA_SUCCESS) {
		free(buffer);
		return (0);
	}
	for (i = 0; i < n && same; i++)
		same = buffer[i] == value;
	free(buffer);
	return (same);
}

/* The threads of the stress and the cycles each makes. */
#define VMM_THREADS 4
#define VMM_ROUNDS 40

/* A cycle of the whole API on a range of the thread's own. */
static void *
cycle_main(void *argument)
{
	CUmemAccessDesc rw = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	CUmemAllocationProp prop = prop_make(0);
	CUmemGenericAllocationHandle h;
	CUdeviceptr r;
	int round;

	(void)argument;
	if (cuCtxSetCurrent(ctx) != CUDA_SUCCESS)
		t_fails++;
	for (round = 0; round < VMM_ROUNDS; round++) {
		if (cuMemAddressReserve(&r, 2 * gran, 0, 0, 0) != CUDA_SUCCESS ||
		    cuMemCreate(&h, gran, &prop, 0) != CUDA_SUCCESS ||
		    cuMemMap(r, gran, 0, h, 0) != CUDA_SUCCESS ||
		    cuMemSetAccess(r, gran, &rw, 1) != CUDA_SUCCESS ||
		    cuMemsetD8(r, PATTERN, gran) != CUDA_SUCCESS ||
		    !bytes_are(r, gran, PATTERN) ||
		    cuMemUnmap(r, gran) != CUDA_SUCCESS ||
		    cuMemRelease(h) != CUDA_SUCCESS ||
		    cuMemAddressFree(r, 2 * gran) != CUDA_SUCCESS)
			t_fails++;
	}
	return (NULL);
}

static void
check_threads(void)
{
	pthread_t threads[VMM_THREADS];
	unsigned reservations, physical, mappings;
	int i;

	for (i = 0; i < VMM_THREADS; i++)
		CHECK_EQ(pthread_create(&threads[i], NULL, cycle_main, NULL), 0);
	for (i = 0; i < VMM_THREADS; i++)
		CHECK_EQ(pthread_join(threads[i], NULL), 0);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(reservations, 0);
	CHECK_EQ(physical, 0);
	CHECK_EQ(mappings, 0);
}

static void
check_names(void)
{
	const char *name = NULL;

	CHECK_EQ(CUDA_ERROR_ALREADY_MAPPED, 208);
	CHECK_EQ(CUDA_ERROR_NOT_MAPPED, 211);
	CHECK_EQ(cuGetErrorName(CUDA_ERROR_ALREADY_MAPPED, &name), CUDA_SUCCESS);
	CHECK_STR(name, "CUDA_ERROR_ALREADY_MAPPED");
	CHECK_EQ(cuGetErrorName(CUDA_ERROR_NOT_MAPPED, &name), CUDA_SUCCESS);
	CHECK_STR(name, "CUDA_ERROR_NOT_MAPPED");
	CHECK_EQ(CU_MEM_ACCESS_FLAGS_PROT_READWRITE, 3);
	CHECK_EQ(CU_MEM_ALLOC_GRANULARITY_RECOMMENDED, 1);
	CHECK_EQ(sizeof(CUmemAllocationProp), 32);
	CHECK_EQ(sizeof(CUmemAccessDesc), 12);
}

/* The mapping with its access and the data of a mapping.  The files are part
 * of this translation unit: their checks count in the summary of the run and
 * a failure of one of them fails the program. */
#include "vmm_map_test.c"
#include "vmm_data_test.c"

int
main(int argc, char **argv)
{
	CUmemAllocationProp prop = prop_make(0);
	size_t least = 0;

	if (argc < 2) {
		fprintf(stderr, "usage: vmm_test preinit|main\n");
		return (2);
	}
	if (strcmp(argv[1], "preinit") == 0) {
		gran = 1;
		check_all_refuse(CUDA_ERROR_NOT_INITIALIZED);
		CHECK_EQ(cuMemRelease(BOGUS_HANDLE), CUDA_ERROR_NOT_INITIALIZED);
		(void)cuMemGetAllocationGranularity(&least, &prop,
		    CU_MEM_ALLOC_GRANULARITY_MINIMUM);
		return (t_done("vmm_test preinit"));
	}
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxCreate(&ctx2, 0, 0), CUDA_SUCCESS);
	/* Restore the first binding before testing an empty stack. */
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	gran = 1;
	check_all_refuse(CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemRelease(BOGUS_HANDLE), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	check_granularity();
	check_reserve();
	check_free();
	check_create();
	check_release_elsewhere();
	check_no_backend();
	check_map_arguments();
	check_access_arguments();
	check_unmap_arguments();
	check_data();
	check_protect_failure();
	check_unmap_failure();
	check_teardown();
	check_teardown_refused();
	check_threads();
	check_names();
	CHECK_EQ(cuCtxDestroy(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("vmm_test"));
}
