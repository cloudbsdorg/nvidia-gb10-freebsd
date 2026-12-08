/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_attributes.c - the failures of the queries of a device: the
 * attribute of a device that is not there and the limit of the visibility.
 */
#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

int
attribute_error_test(void)
{
	static const CUdevice_attribute attributes[] = {
		CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK,
		CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK,
		CU_DEVICE_ATTRIBUTE_WARP_SIZE,
		CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT,
		CU_DEVICE_ATTRIBUTE_INTEGRATED,
		CU_DEVICE_ATTRIBUTE_PCI_BUS_ID,
		CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID,
		CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID,
		CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR,
		CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR,
		CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH,
		CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN,
		CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED
	};
	size_t i;
	int value;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	/* Time: O(attributes); Space: O(1). */
	for (i = 0; i < sizeof(attributes) / sizeof(attributes[0]); i++) {
		value = 4242;
		CHECK_EQ(cuDeviceGetAttribute(&value, attributes[i], 42),
		    CUDA_ERROR_INVALID_DEVICE);
		CHECK_EQ(value, 4242);
	}
	value = 4242;
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH, 0), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(value, 4242);
	value = 4242;
	CHECK_EQ(cuDeviceGetAttribute(&value, (CUdevice_attribute)99999, 0),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(value, 4242);
	return (t_done("api attribute failures preserve the output"));
}

int
visibility_cap_test(void)
{
	int count = -1;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, 64);
	return (t_done("api visibility accepts exactly 64 entries"));
}
