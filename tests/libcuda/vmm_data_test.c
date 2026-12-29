/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * vmm_data_test.c - the data of a mapping, a set-access that fails and what
 * is left of the memory when the context goes.
 *
 * The file is part of the translation unit of vmm_test.c, which includes it
 * after the fixtures it shares with it: it is not a program of its own and
 * it does not compile alone.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "cuda_vmm_internal.h"
#include "t.h"

static void
check_data(void)
{
	CUmemAccessDesc rw = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	CUmemAccessDesc ro = access_make(CU_MEM_ACCESS_FLAGS_PROT_READ);
	CUmemAccessDesc none = access_make(CU_MEM_ACCESS_FLAGS_PROT_NONE);
	CUmemGenericAllocationHandle p1 = memory_make(2 * gran);
	CUmemGenericAllocationHandle p2 = memory_make(gran);
	CUdeviceptr r = 0;
	unsigned char byte = 0;

	CHECK_EQ(cuMemAddressReserve(&r, 5 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r, 2 * gran, 0, p1, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r + 2 * gran, gran, 0, p2, 0), CUDA_SUCCESS);
	/* No access yet: the device may not touch the range. */
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemSetAccess") != NULL);
	CHECK_EQ(cuMemsetD8(r, PATTERN, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemsetD32(r, 0, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyHtoD(r, &byte, 1), CUDA_ERROR_INVALID_VALUE);
	/* One call gives the access of both mappings. */
	CHECK_EQ(cuMemSetAccess(r, 3 * gran, &rw, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8(r + gran, PATTERN, gran), CUDA_SUCCESS);
	CHECK(bytes_are(r + gran, gran, PATTERN));
	CHECK(bytes_are(r, gran, 0));
	/* The second half of the first memory, shown where the first half
	 * of nothing was: the offset names the bytes. */
	CHECK_EQ(cuMemMap(r + 3 * gran, gran, gran, p1, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemSetAccess(r + 3 * gran, gran, &rw, 1), CUDA_SUCCESS);
	CHECK(bytes_are(r + 3 * gran, gran, PATTERN));
	CHECK_EQ(cuMemcpyDtoD(r + 2 * gran, r + 3 * gran, gran), CUDA_SUCCESS);
	CHECK(bytes_are(r + 2 * gran, gran, PATTERN));
	/* A free is not an unmap, and the range stays. */
	CHECK_EQ(cuMemFree(r + 3 * gran), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemUnmap") != NULL);
	CHECK_EQ(cuMemFree(r), CUDA_ERROR_INVALID_VALUE);
	CHECK(bytes_are(r + 3 * gran, gran, PATTERN));
	/* Read only: a read is allowed and a write is not. */
	CHECK_EQ(cuMemSetAccess(r + 3 * gran, gran, &ro, 1), CUDA_SUCCESS);
	CHECK(bytes_are(r + 3 * gran, gran, PATTERN));
	CHECK_EQ(cuMemsetD8(r + 3 * gran, 0, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "write") != NULL);
	CHECK_EQ(cuMemcpyHtoD(r + 3 * gran, &byte, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemcpyDtoD(r + 3 * gran, r, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "destination") != NULL);
	CHECK(strstr(cudaNativeFailureReason(), "READWRITE") != NULL);
	CHECK_EQ(cuMemcpyDtoD(r, r + 3 * gran, 1), CUDA_SUCCESS);
	/* No access: nothing is allowed, and the memory is kept. */
	CHECK_EQ(cuMemSetAccess(r + 3 * gran, gran, &none, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&byte, r + 3 * gran, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "source") != NULL);
	CHECK_EQ(cuMemSetAccess(r + 3 * gran, gran, &rw, 1), CUDA_SUCCESS);
	CHECK(bytes_are(r + 3 * gran, gran, PATTERN));
	/* The memory outlives its handle: the mappings keep it. */
	CHECK_EQ(cuMemRelease(p1), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r + 4 * gran, gran, 0, p1, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK(bytes_are(r + 3 * gran, gran, PATTERN));
	CHECK_EQ(cuMemUnmap(r, 2 * gran), CUDA_SUCCESS);
	CHECK(bytes_are(r + 3 * gran, gran, PATTERN));
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_ERROR_INVALID_VALUE);
	/* Mapped again, the range is without access again. */
	CHECK_EQ(cuMemMap(r, gran, 0, p2, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(r + 2 * gran, 2 * gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(p2), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(r, 5 * gran), CUDA_SUCCESS);
}

/* A set-access that fails and cannot put the old access back leaves the
 * device without access, and the mapping says so. */
static void
check_protect_failure(void)
{
	CUmemAccessDesc rw = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	CUmemAccessDesc ro = access_make(CU_MEM_ACCESS_FLAGS_PROT_READ);
	CUmemGenericAllocationHandle h = memory_make(gran);
	CUdeviceptr r = 0;
	unsigned char byte = 0;

	CHECK_EQ(cuMemAddressReserve(&r, gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemSetAccess(r, gran, &rw, 1), CUDA_SUCCESS);
	/* The new tables are refused and the old ones come back. */
	cuda_fake_vmm_fail_protect(1);
	CHECK_EQ(cuMemSetAccess(r, gran, &ro, 1), CUDA_ERROR_UNKNOWN);
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8(r, PATTERN, 1), CUDA_SUCCESS);
	/* Both are refused: no access is the truth. */
	cuda_fake_vmm_fail_protect(2);
	CHECK_EQ(cuMemSetAccess(r, gran, &ro, 1), CUDA_ERROR_UNKNOWN);
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemSetAccess(r, gran, &rw, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(r, gran), CUDA_SUCCESS);
}

/* A provider that refuses to unmap leaves the range mapped: the call says
 * so, the memory is still there and readable, and a second call ends it. */
static void
check_unmap_failure(void)
{
	CUmemAccessDesc rw = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	CUmemGenericAllocationHandle h = memory_make(2 * gran);
	CUdeviceptr r = 0;
	unsigned reservations, physical, mappings;
	unsigned char byte = 0;

	CHECK_EQ(cuMemAddressReserve(&r, 2 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemSetAccess(r, gran, &rw, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemsetD8(r, PATTERN, 1), CUDA_SUCCESS);
	cuda_fake_vmm_fail_unmap(1);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_ERROR_UNKNOWN);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(mappings, 1);
	/* The mapping that was refused is still a mapping. */
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_SUCCESS);
	CHECK_EQ(byte, PATTERN);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_SUCCESS);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(mappings, 0);
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRelease(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(r, 2 * gran), CUDA_SUCCESS);
}

static void
check_teardown(void)
{
	CUmemAccessDesc rw = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	CUmemGenericAllocationHandle h;
	unsigned reservations, physical, mappings;
	CUdeviceptr r = 0, kept = 0;
	CUcontext third = NULL;

	CHECK_EQ(cuCtxCreate(&third, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(third), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressReserve(&r, 2 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressReserve(&kept, gran, 0, 0, 0), CUDA_SUCCESS);
	h = memory_make(2 * gran);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemSetAccess(r, gran, &rw, 1), CUDA_SUCCESS);
	(void)memory_make(gran);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(mappings, 1);
	CHECK(reservations >= 2 && physical >= 2);
	/* The context goes with a mapping, a handle and two ranges left. */
	CHECK_EQ(cuCtxDestroy(third), CUDA_SUCCESS);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(reservations, 0);
	CHECK_EQ(physical, 0);
	CHECK_EQ(mappings, 0);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(h), CUDA_ERROR_INVALID_VALUE);
}

/* The provider refuses to unmap while the context goes: nobody can be told,
 * the mapping stays on its range, and nothing is reached afterwards: not
 * the range, the memory or the record (the sanitizer finds a record that is
 * not freed, or one used after the free). */
static void
check_teardown_refused(void)
{
	CUmemAccessDesc rw = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
	CUmemGenericAllocationHandle h;
	unsigned reservations, physical, mappings;
	unsigned char byte = 0;
	unsigned unmaps;
	CUdeviceptr r = 0;
	CUcontext fourth = NULL;

	CHECK_EQ(cuCtxCreate(&fourth, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(fourth), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressReserve(&r, gran, 0, 0, 0), CUDA_SUCCESS);
	h = memory_make(gran);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemSetAccess(r, gran, &rw, 1), CUDA_SUCCESS);
	unmaps = cuda_fake_vmm_unmap_calls();
	cuda_fake_vmm_fail_unmap(1);
	CHECK_EQ(cuCtxDestroy(fourth), CUDA_SUCCESS);
	/* The refused unmap of the teardown is asked again before the memory
	 * and the range go. */
	CHECK_EQ(cuda_fake_vmm_unmap_calls(), unmaps + 2);
	cuda_vmm_test_counts(&reservations, &physical, &mappings);
	CHECK_EQ(mappings, 0);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(&byte, r, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAddressFree(r, gran), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRelease(h), CUDA_ERROR_INVALID_VALUE);
}
