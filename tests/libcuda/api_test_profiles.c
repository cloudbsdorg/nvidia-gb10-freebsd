/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_profiles.c - the profiles mode of the api_test program: the
 * devices of the synthetic provider, one profile each.
 */
#include <string.h>

#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

int
profiles_test(void)
{
	CUuuid a, b;
	CUdevice dev = -1;
	size_t bytes = 0;
	char name[64];
	int count = 0;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, 2);
	CHECK_EQ(cuDeviceGet(&dev, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetName(name, sizeof(name), dev), CUDA_SUCCESS);
	CHECK_STR(name, "cuda-native fake GB206");
	CHECK_EQ(cuDeviceGetUuid(&a, dev), CUDA_SUCCESS);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, 36);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, 0);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_INTEGRATED, 0);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID, 0);
	CHECK_EQ(cuDeviceGet(&dev, 1), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetName(name, sizeof(name), dev), CUDA_SUCCESS);
	CHECK_STR(name, "cuda-native fake GB10");
	CHECK_EQ(cuDeviceGetUuid(&b, dev), CUDA_SUCCESS);
	CHECK(memcmp(a.bytes, b.bytes, sizeof(a.bytes)) != 0);
	CHECK(memcmp(a.bytes, gb206_uuid, sizeof(a.bytes)) == 0);
	CHECK(memcmp(b.bytes, gb10_uuid, sizeof(b.bytes)) == 0);
	CHECK_EQ(cuDeviceTotalMem(&bytes, dev), CUDA_SUCCESS);
	CHECK_EQ(bytes, (size_t)128 * 1024 * 1024 * 1024);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, 48);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, 12);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, 1);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_INTEGRATED, 1);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID, 15);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_PCI_BUS_ID, 1);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID, 0);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, 1024);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_WARP_SIZE, 32);
	return (t_done("api profiles"));
}
