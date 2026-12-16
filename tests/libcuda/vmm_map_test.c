/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * vmm_map_test.c - the mapping of an allocation in a reservation and the
 * access of it: the arguments of every call and every error path of it.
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
check_map_arguments(void)
{
	CUmemGenericAllocationHandle h = memory_make(2 * gran), other = 0;
	CUdeviceptr r = 0, outside = 0;

	CHECK_EQ(cuMemAddressReserve(&r, 4 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressReserve(&outside, gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemMap(r, 0, 0, h, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemMap(r, gran + 1, 0, h, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "size of a mapping") != NULL);
	CHECK_EQ(cuMemMap(r + 1, gran, 0, h, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "address of a mapping") != NULL);
	CHECK(strstr(cudaNativeFailureReason(),
	    "cuMemGetAllocationGranularity") != NULL);
	CHECK_EQ(cuMemMap(r, gran, 1, h, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "offset of a mapping") != NULL);
	CHECK_EQ(cuMemMap(BOGUS_ADDRESS, gran, 0, h, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemMap(r + 3 * gran, 2 * gran, 0, h, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "reservation") != NULL);
	CHECK_EQ(cuMemMap(r, gran, 0, BOGUS_HANDLE, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemMap(r, gran, 2 * gran, h, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemMap(r, 2 * gran, gran, h, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "past the end") != NULL);
	/* The memory of another context. */
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	other = memory_make(gran);
	CHECK_EQ(cuMemMap(r, gran, 0, other, 0), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 0), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemRelease(other), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	/* A first mapping, then one that meets it. */
	CHECK_EQ(cuMemMap(r + gran, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r + gran, gran, gran, h, 0), CUDA_ERROR_ALREADY_MAPPED);
	CHECK_EQ(cuMemMap(r, 2 * gran, 0, h, 0), CUDA_ERROR_ALREADY_MAPPED);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(r, 2 * gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(outside, gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(r, 4 * gran), CUDA_SUCCESS);
}

static void
check_access_arguments(void)
{
	CUmemAccessDesc rw = access_make(CU_MEM_ACCESS_FLAGS_PROT_READWRITE), bad;
	CUmemGenericAllocationHandle h = memory_make(gran);
	CUdeviceptr r = 0;

	CHECK_EQ(cuMemAddressReserve(&r, 2 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemSetAccess(r, gran, NULL, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemSetAccess(r, gran, &rw, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemSetAccess(r, 0, &rw, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemSetAccess(BOGUS_ADDRESS, gran, &rw, 1),
	    CUDA_ERROR_INVALID_VALUE);
	bad = rw;
	bad.flags = (CUmemAccess_flags)2;
	CHECK_EQ(cuMemSetAccess(r, gran, &bad, 1), CUDA_ERROR_INVALID_VALUE);
	bad = rw;
	bad.location.type = CU_MEM_LOCATION_TYPE_HOST;
	CHECK_EQ(cuMemSetAccess(r, gran, &bad, 1), CUDA_ERROR_INVALID_VALUE);
	bad = rw;
	bad.location.id = 1;
	CHECK_EQ(cuMemSetAccess(r, gran, &bad, 1), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "peer access") != NULL);
	/* The range holds no mapping, or part of one. */
	CHECK_EQ(cuMemSetAccess(r + gran, gran, &rw, 1), CUDA_ERROR_NOT_MAPPED);
	CHECK_EQ(cuMemSetAccess(r, 2 * gran, &rw, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemSetAccess(r, gran, &rw, 1), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx2), CUDA_SUCCESS);
	CHECK_EQ(cuMemSetAccess(r, gran, &rw, 1), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(r, 2 * gran), CUDA_SUCCESS);
}

static void
check_unmap_arguments(void)
{
	CUmemGenericAllocationHandle h = memory_make(2 * gran);
	CUdeviceptr r = 0, whole = 0;

	CHECK_EQ(cuMemAddressReserve(&r, 4 * gran, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(r, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(BOGUS_ADDRESS, gran), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_ERROR_NOT_MAPPED);
	CHECK_EQ(cuMemMap(r, gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(r + gran, gran, gran, h, 0), CUDA_SUCCESS);
	/* A range that cuts a mapping, or holds a hole, is not unmapped. */
	CHECK_EQ(cuMemUnmap(r, gran / 2), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(r + gran / 2, gran), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(r + gran, 2 * gran), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(r + 2 * gran, gran), CUDA_ERROR_NOT_MAPPED);
	CHECK_EQ(cuMemAddressFree(r, 4 * gran), CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "cuMemUnmap") != NULL);
	/* Both mappings in one call. */
	CHECK_EQ(cuMemUnmap(r, 2 * gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(r, gran), CUDA_ERROR_NOT_MAPPED);
	whole = r;
	CHECK_EQ(cuMemMap(whole, 2 * gran, 0, h, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(whole, 2 * gran), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(h), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(r, 4 * gran), CUDA_SUCCESS);
}
