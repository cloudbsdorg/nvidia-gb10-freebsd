/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * A retained allocation may outlive its mapping, and a mapping may outlive
 * the last handle. Exercise both orders on the fake provider.
 */
#include <limits.h>

#include <cuda.h>
#include "cuda_vmm_internal.h"
#include "t.h"

/* Use the second device so a zeroed property cannot pass for its ordinal. */
enum { TEST_DEVICE = 1, RESERVATION_PAGES = 2 };

static void *
address(CUdeviceptr ptr)
{
	return ((void *)(uintptr_t)ptr);
}

static void
check_entry(CUresult expected)
{
	CUmemGenericAllocationHandle handle = 0;
	CUmemAllocationProp prop = {0};

	CHECK_EQ(cuMemGetAllocationPropertiesFromHandle(&prop, handle), expected);
	CHECK_EQ(cuMemRetainAllocationHandle(&handle, NULL), expected);
	CHECK_EQ(cuMemGetAccess(NULL, NULL, 0), expected);
}

/* The single-threaded fixture can exhaust the reference counter without
 * issuing billions of retain calls. Restore it before cleanup. */
static void
check_ref_limit(CUmemGenericAllocationHandle handle, CUdeviceptr ptr,
    size_t page)
{
	struct cuda_vmm_physical *physical;
	CUmemGenericAllocationHandle held = 0;
	unsigned saved;

	pthread_mutex_lock(&cuda_vmm_lock);
	physical = cuda_vmm_physical_find(handle);
	CHECK(physical != NULL);
	if (physical == NULL) {
		pthread_mutex_unlock(&cuda_vmm_lock);
		return;
	}
	saved = physical->refs;
	physical->refs = UINT_MAX;
	pthread_mutex_unlock(&cuda_vmm_lock);
	CHECK_EQ(cuMemRetainAllocationHandle(&held, address(ptr + page)),
	    CUDA_ERROR_OUT_OF_MEMORY);
	CHECK_EQ(held, 0);
	CHECK_EQ(cuMemMap(ptr, page, 0, handle, 0), CUDA_ERROR_OUT_OF_MEMORY);
	pthread_mutex_lock(&cuda_vmm_lock);
	physical->refs = saved;
	pthread_mutex_unlock(&cuda_vmm_lock);
}

static void
check_properties(CUmemGenericAllocationHandle original, CUmemAllocationProp *prop)
{
	enum { INVALID_DEVICE = -1 };
	CUmemAllocationProp out;

	/* The saved properties must not alias the caller's input. */
	prop->location.id = INVALID_DEVICE;
	memset(&out, UCHAR_MAX, sizeof(out));
	CHECK_EQ(cuMemGetAllocationPropertiesFromHandle(NULL, original),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemGetAllocationPropertiesFromHandle(&out, original),
	    CUDA_SUCCESS);
	CHECK_EQ(out.type, prop->type);
	CHECK_EQ(out.location.type, prop->location.type);
	CHECK_EQ(out.location.id, TEST_DEVICE);
	CHECK_EQ(out.requestedHandleTypes, CU_MEM_HANDLE_TYPE_NONE);
	CHECK_EQ(out.allocFlags.usage, 0);
	CHECK_EQ(out.allocFlags.compressionType, 0);
	CHECK_EQ(out.allocFlags.gpuDirectRDMACapable, 0);
	CHECK(out.win32HandleMetaData == NULL);
}

static void
check_access(CUdeviceptr va, size_t page)
{
	CUmemAccessDesc desc = {
		.location = { .type = CU_MEM_LOCATION_TYPE_DEVICE, .id = TEST_DEVICE },
		.flags = CU_MEM_ACCESS_FLAGS_PROT_READ
	};
	unsigned long long flags = ULLONG_MAX;
	CUdeviceptr mapped = va + page;

	CHECK_EQ(cuMemGetAccess(NULL, &desc.location, mapped), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemGetAccess(&flags, NULL, mapped), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemGetAccess(&flags, &desc.location, va), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemGetAccess(&flags, &desc.location, mapped + page),
	    CUDA_ERROR_INVALID_VALUE);
	desc.location.type = CU_MEM_LOCATION_TYPE_HOST;
	CHECK_EQ(cuMemGetAccess(&flags, &desc.location, mapped),
	    CUDA_ERROR_INVALID_VALUE);
	desc.location.type = CU_MEM_LOCATION_TYPE_DEVICE;
	desc.location.id = 0;
	CHECK_EQ(cuMemGetAccess(&flags, &desc.location, mapped),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(flags, ULLONG_MAX);
	desc.location.id = TEST_DEVICE;
	CHECK_EQ(cuMemGetAccess(&flags, &desc.location, mapped), CUDA_SUCCESS);
	CHECK_EQ(flags, CU_MEM_ACCESS_FLAGS_PROT_NONE);
	CHECK_EQ(cuMemSetAccess(mapped, page, &desc, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAccess(&flags, &desc.location, mapped + page - 1),
	    CUDA_SUCCESS);
	CHECK_EQ(flags, CU_MEM_ACCESS_FLAGS_PROT_READ);
	desc.flags = CU_MEM_ACCESS_FLAGS_PROT_READWRITE;
	CHECK_EQ(cuMemSetAccess(mapped, page, &desc, 1), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAccess(&flags, &desc.location, mapped), CUDA_SUCCESS);
	CHECK_EQ(flags, CU_MEM_ACCESS_FLAGS_PROT_READWRITE);
}

int
main(void)
{
	CUcontext ctx = NULL, other = NULL;
	CUmemAllocationProp prop = {
		.type = CU_MEM_ALLOCATION_TYPE_PINNED,
		.location = {
			.type = CU_MEM_LOCATION_TYPE_DEVICE,
			.id = TEST_DEVICE
		}
	};
	CUmemAllocationProp out = {0};
	CUmemGenericAllocationHandle original = 0, held = 0, again = 0;
	CUdeviceptr va = 0;
	size_t page = 0;
	unsigned reservations, objects, mappings;

	check_entry(CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	check_entry(CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, TEST_DEVICE), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);
	cuda_vmm_test_no_backend(1);
	check_entry(CUDA_ERROR_NOT_SUPPORTED);
	cuda_vmm_test_no_backend(0);
	check_entry(CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemGetAllocationGranularity(&page, &prop,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressReserve(&va, page * RESERVATION_PAGES, 0, 0, 0),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemCreate(&original, page, &prop, 0), CUDA_SUCCESS);
	check_properties(original, &prop);
	CHECK_EQ(cuMemRetainAllocationHandle(&held,
	    address(va + RESERVATION_PAGES * page)), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRetainAllocationHandle(&held, address(va)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemMap(va + page, page, 0, original, 0), CUDA_SUCCESS);
	check_access(va, page);
	check_ref_limit(original, va, page);
	CHECK_EQ(cuMemMap(va, page, 0, original, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemRetainAllocationHandle(&held, address(va + page)),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(held), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(va, page), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAllocationPropertiesFromHandle(&out, original),
	    CUDA_SUCCESS);
	held = 0;
	CHECK_EQ(cuMemRetainAllocationHandle(NULL, address(va + page)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRetainAllocationHandle(&held, address(va + page - 1)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(held, 0);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, TEST_DEVICE), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(other), CUDA_SUCCESS);
	unsigned long long access = ULLONG_MAX;
	CUmemLocation location = { .type = CU_MEM_LOCATION_TYPE_DEVICE,
	    .id = TEST_DEVICE };
	CHECK_EQ(cuMemGetAccess(&access, &location, va + page),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(access, ULLONG_MAX);
	CHECK_EQ(cuMemRetainAllocationHandle(&held, address(va + page)),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuMemGetAllocationPropertiesFromHandle(&out, original),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(ctx), CUDA_SUCCESS);

	CHECK_EQ(cuMemRelease(original), CUDA_SUCCESS);
	out.type = CU_MEM_ALLOCATION_TYPE_INVALID;
	CHECK_EQ(cuMemGetAllocationPropertiesFromHandle(&out, original),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(out.type, CU_MEM_ALLOCATION_TYPE_INVALID);
	CHECK_EQ(cuMemRetainAllocationHandle(&held, address(va + page)),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(original), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRetainAllocationHandle(&again,
	    address(va + page * RESERVATION_PAGES - 1)), CUDA_SUCCESS);
	CHECK_EQ(cuMemUnmap(va + page, page), CUDA_SUCCESS);
	CHECK_EQ(cuMemRetainAllocationHandle(&original, address(va + page)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRelease(held), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetAllocationPropertiesFromHandle(&out, again), CUDA_SUCCESS);
	CHECK_EQ(out.type, CU_MEM_ALLOCATION_TYPE_PINNED);
	CHECK_EQ(cuMemMap(va, page, 0, again, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemRetainAllocationHandle(&held, address(va + page)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemUnmap(va, page), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(again), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(again), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemRetainAllocationHandle(&held, address(va)),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuMemAddressFree(va, page * RESERVATION_PAGES), CUDA_SUCCESS);
	cuda_vmm_test_counts(&reservations, &objects, &mappings);
	CHECK_EQ(reservations, 0);
	CHECK_EQ(objects, 0);
	CHECK_EQ(mappings, 0);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("vmm_handles_test"));
}
