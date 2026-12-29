/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Device alias checks for a Driver mapping queried through the Runtime.
 */
#ifndef CUDA_NATIVE_TEST_POINTER_VMM_H_
#define CUDA_NATIVE_TEST_POINTER_VMM_H_

static void
check_vmm_alias(void)
{
	const CUmemAllocationProp backing = {
		.type = CU_MEM_ALLOCATION_TYPE_PINNED,
		.location = { .type = CU_MEM_LOCATION_TYPE_DEVICE,
		    .id = POINTER_OWNER_DEVICE },
	};
	CUmemAccessDesc access = {
		.location = { .type = CU_MEM_LOCATION_TYPE_DEVICE,
		    .id = POINTER_OWNER_DEVICE },
		.flags = CU_MEM_ACCESS_FLAGS_PROT_READ,
	};
	struct cudaPointerAttributes attrs;
	CUmemGenericAllocationHandle allocation = 0;
	CUdeviceptr address = 0;
	const void *pointer;
	size_t bytes = 0;

	CHECK_EQ(cuMemGetAllocationGranularity(&bytes, &backing,
	    CU_MEM_ALLOC_GRANULARITY_MINIMUM), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressReserve(&address, bytes, 0, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemCreate(&allocation, bytes, &backing, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemMap(address, bytes, 0, allocation, 0), CUDA_SUCCESS);
	pointer = (const void *)(uintptr_t)address;
	CHECK_EQ(cudaPointerGetAttributes(&attrs, pointer), cudaSuccess);
	CHECK_EQ(attrs.type, cudaMemoryTypeDevice);
	CHECK_EQ(attrs.device, POINTER_OWNER_DEVICE);
	CHECK(attrs.devicePointer == NULL);
	CHECK_EQ(cuMemSetAccess(address, bytes, &access, 1), CUDA_SUCCESS);
	CHECK_EQ(cudaPointerGetAttributes(&attrs, pointer), cudaSuccess);
	CHECK(attrs.devicePointer == pointer);
	access.flags = CU_MEM_ACCESS_FLAGS_PROT_NONE;
	CHECK_EQ(cuMemSetAccess(address, bytes, &access, 1), CUDA_SUCCESS);
	CHECK_EQ(cudaPointerGetAttributes(&attrs, pointer), cudaSuccess);
	CHECK(attrs.devicePointer == NULL);
	CHECK_EQ(cuMemUnmap(address, bytes), CUDA_SUCCESS);
	CHECK_EQ(cuMemRelease(allocation), CUDA_SUCCESS);
	CHECK_EQ(cuMemAddressFree(address, bytes), CUDA_SUCCESS);
}
#endif
