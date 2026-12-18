/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef LIBCUDA_NVRM_SCRIPTED_ATTRIBUTES_H_
#define LIBCUDA_NVRM_SCRIPTED_ATTRIBUTES_H_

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
};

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
}

#endif
