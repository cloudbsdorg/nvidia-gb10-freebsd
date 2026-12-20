/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef LIBCUDA_NVRM_SCRIPTED_ATTRIBUTES_H_
#define LIBCUDA_NVRM_SCRIPTED_ATTRIBUTES_H_

#include <stdbool.h>

#include <nvrm/nvrm.h>

#include "cuda_nvrm.h"
#include "t.h"

/* Warp and block limits come from the public CUDA launch model. */
enum {
	WARP_THREADS = 32,
	BLOCK_THREADS = 1024,
	DEFAULT_BLOCK_SHARED_BYTES = 48 * 1024,
	/* The fixture sets the card's PCI slot independently of its product. */
	SCRIPTED_PCI_SLOT = 0,
	ATTRIBUTE_UNWRITTEN = -1,
	/* The provider's VMM allocator needs the GPU's two-mebibyte page. */
	VMM_PAGE_BYTES = 2 * 1024 * 1024,
	/* A card can expose small pages without supporting that allocation. */
	SMALL_PAGE_BYTES = 4 * 1024,
};

/* Override the queried page list without changing the scripted RM device. */
static nvrm_list scripted_vmm_pages;

static const nvrm_device_info *
with_vmm_page_list(const nvrm_device *device)
{
	static nvrm_device_info updated;
	const nvrm_device_info *info = nvrm_device_info_get(device);

	if (info == NULL)
		return (NULL);
	updated = *info;
	updated.page_sizes = scripted_vmm_pages;
	return (&updated);
}

static void
check_vmm_attribute(const cuda_nvrm_api *api, CUdevice device)
{
	cuda_nvrm_api with_pages = *api;
	int value = ATTRIBUTE_UNWRITTEN;

	scripted_vmm_pages = (nvrm_list) {
		.count = 2,
		.value = { SMALL_PAGE_BYTES, VMM_PAGE_BYTES },
		.reason = NVRM_R_NONE,
	};
	with_pages.device_info_get = with_vmm_page_list;
	cudaNvrmBindApi(&with_pages);
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, device),
	    CUDA_SUCCESS);
	CHECK_EQ(value, true);

	scripted_vmm_pages.count--;
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, device),
	    CUDA_SUCCESS);
	CHECK_EQ(value, false);

	scripted_vmm_pages.count++;
	scripted_vmm_pages.reason = NVRM_R_NOT_QUERIED;
	value = ATTRIBUTE_UNWRITTEN;
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, device),
	    CUDA_SUCCESS);
	CHECK_EQ(value, false);

	scripted_vmm_pages.reason = NVRM_R_NONE;
	scripted_vmm_pages.count = NVRM_MAX_CLASSES + 1;
	value = ATTRIBUTE_UNWRITTEN;
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, device),
	    CUDA_SUCCESS);
	CHECK_EQ(value, false);
	cudaNvrmBindApi(api);
}

static const nvrm_device_info *
without_shared_memory_limit(const nvrm_device *device)
{
	static nvrm_device_info masked;
	const nvrm_device_info *info = nvrm_device_info_get(device);

	if (info == NULL)
		return (NULL);
	masked = *info;
	masked.max_smem_per_wg.reason = NVRM_R_FAMILY_NO_VALUE;
	return (&masked);
}

static void
check_device_attributes(const cuda_nvrm_api *api, CUdevice device)
{
	int value = ATTRIBUTE_UNWRITTEN;
	cuda_nvrm_api without_limit = *api;

	CHECK_EQ(cuDeviceGetAttribute(&value, CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID,
	    device), CUDA_SUCCESS);
	CHECK_EQ(value, SCRIPTED_PCI_SLOT);
	CHECK_EQ(cuDeviceGetAttribute(&value, CU_DEVICE_ATTRIBUTE_WARP_SIZE,
	    device), CUDA_SUCCESS);
	CHECK_EQ(value, WARP_THREADS);
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, device), CUDA_SUCCESS);
	CHECK_EQ(value, BLOCK_THREADS);
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK, device), CUDA_SUCCESS);
	CHECK_EQ(value, DEFAULT_BLOCK_SHARED_BYTES);
	CHECK_EQ(cuDeviceGetAttribute(&value, CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH,
	    device), CUDA_SUCCESS);
	CHECK_EQ(value, 0);

	/* Missing family data leaves the caller's output untouched. */
	without_limit.device_info_get = without_shared_memory_limit;
	cudaNvrmBindApi(&without_limit);
	value = ATTRIBUTE_UNWRITTEN;
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK, device),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(value, ATTRIBUTE_UNWRITTEN);
	CHECK(cudaNativeFailureReason()[0] != '\0');
	cudaNvrmBindApi(api);
	check_vmm_attribute(api, device);
}

#endif
