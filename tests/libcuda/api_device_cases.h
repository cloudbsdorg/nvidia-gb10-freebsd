/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 * Core, synthetic device profile and visibility cases.
 * Included by api_test.c to share its test state.
 */
#ifndef LIBCUDA_API_DEVICE_CASES_H_
#define LIBCUDA_API_DEVICE_CASES_H_

static int
core_test(void)
{
	CUuuid uuid;
	CUdevice dev = -1;
	size_t bytes = 0;
	char name[128], short_name[5], one[2];
	int count = -1, version = -1, value = -1;

	check_abi_values();
	check_error_api();
	CHECK_EQ(cuDriverGetVersion(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDriverGetVersion(&version), CUDA_SUCCESS);
	CHECK_EQ(version, CUDA_VERSION);
	CHECK_EQ(cuDeviceGetCount(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_ERROR_NOT_INITIALIZED);
	value = 42;
	CHECK_EQ(cuDeviceGetAttribute(&value, CU_DEVICE_ATTRIBUTE_WARP_SIZE, 0),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(value, 42);
	CHECK_EQ(cuCtxGetCurrent(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuInit(1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);

	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, 1);
	CHECK_EQ(cuDeviceGet(NULL, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGet(&dev, -1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGet(&dev, 1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGet(&dev, 0), CUDA_SUCCESS);
	CHECK_EQ(dev, 0);

	memset(name, 'x', sizeof(name));
	CHECK_EQ(cuDeviceGetName(NULL, sizeof(name), dev),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetName(name, 0, dev), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetName(name, -1, dev), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetName(name, sizeof(name), 42),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetName(name, sizeof(name), dev), CUDA_SUCCESS);
	CHECK_STR(name, "cuda-native fake GB206");
	memset(short_name, 'x', sizeof(short_name));
	CHECK_EQ(cuDeviceGetName(short_name, sizeof(short_name), dev),
	    CUDA_SUCCESS);
	CHECK_STR(short_name, "cuda");
	one[0] = one[1] = 'x';
	CHECK_EQ(cuDeviceGetName(one, 1, dev), CUDA_SUCCESS);
	CHECK_EQ(one[0], '\0');
	CHECK_EQ(one[1], 'x');

	CHECK_EQ(cuDeviceGetUuid(NULL, dev), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetUuid(&uuid, 42), CUDA_ERROR_INVALID_DEVICE);
	memset(&uuid, 0, sizeof(uuid));
	CHECK_EQ(cuDeviceGetUuid(&uuid, dev), CUDA_SUCCESS);
	CHECK(memcmp(uuid.bytes, gb206_uuid, sizeof(gb206_uuid)) == 0);
	CHECK_EQ(cuDeviceTotalMem(NULL, dev), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceTotalMem(&bytes, 42), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceTotalMem(&bytes, dev), CUDA_SUCCESS);
	CHECK_EQ(bytes, (size_t)16 * 1024 * 1024 * 1024);
	CHECK_EQ(cuDeviceGetAttribute(NULL,
	    CU_DEVICE_ATTRIBUTE_WARP_SIZE, dev), CUDA_ERROR_INVALID_VALUE);
	value = 42;
	CHECK_EQ(cuDeviceGetAttribute(&value, CU_DEVICE_ATTRIBUTE_WARP_SIZE, 42),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(value, 42);
	value = 42;
	CHECK_EQ(cuDeviceGetAttribute(&value, (CUdevice_attribute)99999, dev),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(value, 42);

	check_attribute(dev, CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, 1024);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK,
	    48 * 1024);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_WARP_SIZE, 32);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, 36);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_INTEGRATED, 0);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_PCI_BUS_ID, 1);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID, 0);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID, 0);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, 12);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, 0);
	check_attribute(dev, CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH, 0);
	check_attribute(dev,
	    CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN, 99 * 1024);
	check_attribute(dev,
	    CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, 1);
	check_proc_api();
	check_context_basics(dev);
	return (t_done("api core"));
}

static int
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

static void
uuid_text(const CUuuid *uuid, char out[37])
{
	static const char hex[] = "0123456789abcdef";
	unsigned i, pos = 0;

	for (i = 0; i < 16; i++) {
		if (i == 4 || i == 6 || i == 8 || i == 10)
			out[pos++] = '-';
		out[pos++] = hex[((const unsigned char *)uuid->bytes)[i] >> 4];
		out[pos++] = hex[((const unsigned char *)uuid->bytes)[i] & 15];
	}
	out[pos] = '\0';
}

static int
order_test(int argc, char **argv, int uuids)
{
	char name[64], text[37];
	CUuuid uuid;
	CUdevice dev;
	int count = -1, i;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK_EQ(count, argc);
	for (i = 0; i < argc; i++) {
		CHECK_EQ(cuDeviceGet(&dev, i), CUDA_SUCCESS);
		CHECK_EQ(dev, i);
		if (uuids) {
			CHECK_EQ(cuDeviceGetUuid(&uuid, dev), CUDA_SUCCESS);
			uuid_text(&uuid, text);
			CHECK_STR(text, argv[i]);
		} else {
			CHECK_EQ(cuDeviceGetName(name, sizeof(name), dev),
			    CUDA_SUCCESS);
			CHECK_STR(name, argv[i]);
		}
	}
	CHECK_EQ(cuDeviceGet(&dev, argc), CUDA_ERROR_INVALID_DEVICE);
	return (t_done(uuids ? "api UUID visibility" : "api visibility"));
}

#endif
