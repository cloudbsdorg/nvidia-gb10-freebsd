/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The query of the tool: the devices the driver exposes, their names, their
 * UUIDs, their memory and their attributes.  The fake provider makes every
 * output mode testable without a GPU; the default nvrm provider is
 * deliberately unsupported in cuda-native 0.1.0.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_internal.h"
#include "cuda-native-info-internal.h"

const attribute_spec cuda_native_info_attributes[] = {
	{ CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, "max_threads_per_block" },
	{ CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK,
	    "max_shared_memory_per_block" },
	{ CU_DEVICE_ATTRIBUTE_WARP_SIZE, "warp_size" },
	{ CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, "multiprocessor_count" },
	{ CU_DEVICE_ATTRIBUTE_INTEGRATED, "integrated" },
	{ CU_DEVICE_ATTRIBUTE_PCI_BUS_ID, "pci_bus_id" },
	{ CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID, "pci_device_id" },
	{ CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID, "pci_domain_id" },
	{ CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR,
	    "compute_capability_major" },
	{ CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR,
	    "compute_capability_minor" },
	{ CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH, "cooperative_launch" },
	{ CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN,
	    "max_shared_memory_per_block_optin" },
	{ CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED,
	    "virtual_memory_management_supported" }
};

_Static_assert(sizeof(cuda_native_info_attributes) /
    sizeof(cuda_native_info_attributes[0]) == NATIVE_INFO_ATTRIBUTE_COUNT,
    "the table of the attributes must hold as many attributes as the count");

CUresult
cuda_native_info_query(native_info *info)
{
	CUresult result;
	CUdevice device;
	CUuuid uuid;
	unsigned a;
	int count, driver, i;

	memset(info, 0, sizeof(*info));
	result = cuInit(0);
	if (result != CUDA_SUCCESS)
		return (result);
	result = cuDriverGetVersion(&driver);
	if (result != CUDA_SUCCESS)
		return (result);
	if (driver < 0 || cuda_version_make(&info->cuda,
	    (uint32_t)driver / 1000, ((uint32_t)driver % 1000) / 10, 0, 2) != 0
	    || cuda_version_make(&info->native, CUDA_NATIVE_VERSION / 10000,
	    (CUDA_NATIVE_VERSION / 100) % 100, CUDA_NATIVE_VERSION % 100,
	    3) != 0)
		return (CUDA_ERROR_UNKNOWN);
	info->backend = cudaNativeGetBackendName();
	info->visibility = getenv("CUDA_VISIBLE_DEVICES");
	result = cuDeviceGetCount(&count);
	if (result != CUDA_SUCCESS)
		return (result);
	if (count < 0 || (unsigned)count > CUDA_NATIVE_MAX_DEVICES)
		return (CUDA_ERROR_UNKNOWN);
	info->count = count;
	/* Time: O(devices * attributes); Space: O(1) besides info. */
	for (i = 0; i < count; i++) {
		device_info *out = &info->devices[i];

		out->ordinal = i;
		result = cuDeviceGet(&device, i);
		if (result == CUDA_SUCCESS)
			result = cuDeviceGetName(out->name, sizeof(out->name),
			    device);
		if (result == CUDA_SUCCESS)
			result = cuDeviceGetUuid(&uuid, device);
		if (result == CUDA_SUCCESS)
			result = cuDeviceTotalMem(&out->memory, device);
		if (result != CUDA_SUCCESS)
			return (result);
		cuda_uuid_text(&uuid, out->uuid);
		/* Time: O(attributes); Space: O(1). */
		for (a = 0; a < NATIVE_INFO_ATTRIBUTE_COUNT; a++) {
			out->attribute_supported[a] = 1;
			result = cuDeviceGetAttribute(&out->attributes[a],
			    cuda_native_info_attributes[a].attribute, device);
			if (result == CUDA_ERROR_NOT_SUPPORTED) {
				out->attribute_supported[a] = 0;
				out->attributes[a] = 0;
			} else if (result != CUDA_SUCCESS) {
				return (result);
			}
		}
	}
	return (CUDA_SUCCESS);
}
