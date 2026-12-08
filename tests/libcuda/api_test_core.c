/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_core.c - the core mode of the api_test program: the values of
 * the ABI, the names of the errors, the queries of the device and the
 * basics of the context.
 */
#include <stdint.h>
#include <string.h>

#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

const unsigned char gb206_uuid[16] = {
	0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
	0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01
};
const unsigned char gb10_uuid[16] = {
	0xcb, 0x14, 0xa0, 0x00, 0x00, 0x00, 0x40, 0x00,
	0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02
};

static void
check_abi_values(void)
{
	CHECK_EQ(CUDA_VERSION, 13000);
	CHECK_EQ(CUDA_NATIVE_VERSION, 100);
	/* CPD-OFF -- the published numeric values of the driver API codes: constants of the ABI, one line each; the runtime test lists other codes with other values */
	CHECK_EQ(CUDA_SUCCESS, 0);
	CHECK_EQ(CUDA_ERROR_INVALID_VALUE, 1);
	CHECK_EQ(CUDA_ERROR_OUT_OF_MEMORY, 2);
	CHECK_EQ(CUDA_ERROR_NOT_INITIALIZED, 3);
	CHECK_EQ(CUDA_ERROR_DEINITIALIZED, 4);
	CHECK_EQ(CUDA_ERROR_NO_DEVICE, 100);
	CHECK_EQ(CUDA_ERROR_INVALID_DEVICE, 101);
	CHECK_EQ(CUDA_ERROR_INVALID_CONTEXT, 201);
	CHECK_EQ(CUDA_ERROR_NOT_FOUND, 500);
	CHECK_EQ(CUDA_ERROR_NOT_SUPPORTED, 801);
	CHECK_EQ(CUDA_ERROR_UNKNOWN, 999);
	/* CPD-ON */
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, 1);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK, 8);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_WARP_SIZE, 10);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, 16);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_INTEGRATED, 18);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_PCI_BUS_ID, 33);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID, 34);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID, 50);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, 75);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, 76);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_COOPERATIVE_LAUNCH, 95);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK_OPTIN, 97);
	CHECK_EQ(CU_DEVICE_ATTRIBUTE_VIRTUAL_MEMORY_MANAGEMENT_SUPPORTED, 102);
	CHECK_EQ(CU_GET_PROC_ADDRESS_SUCCESS, 0);
	CHECK_EQ(CU_GET_PROC_ADDRESS_SYMBOL_NOT_FOUND, 1);
	CHECK_EQ(CU_GET_PROC_ADDRESS_VERSION_NOT_SUFFICIENT, 2);
	CHECK_EQ(CU_GET_PROC_ADDRESS_DEFAULT, 0);
	CHECK_EQ(CU_GET_PROC_ADDRESS_LEGACY_STREAM, 1);
	CHECK_EQ(CU_GET_PROC_ADDRESS_PER_THREAD_DEFAULT_STREAM, 2);
	CHECK_EQ(sizeof(CUuuid), 16);
}

void
check_attribute(CUdevice dev, CUdevice_attribute attribute, int expected)
{
	int value = -777;

	CHECK_EQ(cuDeviceGetAttribute(&value, attribute, dev), CUDA_SUCCESS);
	CHECK_EQ(value, expected);
}

static void
check_error_api(void)
{
	static const CUresult errors[] = {
		CUDA_SUCCESS, CUDA_ERROR_INVALID_VALUE, CUDA_ERROR_OUT_OF_MEMORY,
		CUDA_ERROR_NOT_INITIALIZED, CUDA_ERROR_DEINITIALIZED,
		CUDA_ERROR_NO_DEVICE, CUDA_ERROR_INVALID_DEVICE,
		CUDA_ERROR_INVALID_CONTEXT, CUDA_ERROR_NOT_FOUND,
		CUDA_ERROR_NOT_SUPPORTED, CUDA_ERROR_UNKNOWN
	};
	static const char *const names[] = {
		"CUDA_SUCCESS", "CUDA_ERROR_INVALID_VALUE",
		"CUDA_ERROR_OUT_OF_MEMORY", "CUDA_ERROR_NOT_INITIALIZED",
		"CUDA_ERROR_DEINITIALIZED", "CUDA_ERROR_NO_DEVICE",
		"CUDA_ERROR_INVALID_DEVICE", "CUDA_ERROR_INVALID_CONTEXT",
		"CUDA_ERROR_NOT_FOUND", "CUDA_ERROR_NOT_SUPPORTED",
		"CUDA_ERROR_UNKNOWN"
	};
	const char *text;
	size_t i;

	for (i = 0; i < sizeof(errors) / sizeof(errors[0]); i++) {
		text = NULL;
		CHECK_EQ(cuGetErrorName(errors[i], &text), CUDA_SUCCESS);
		CHECK_STR(text, names[i]);
		text = NULL;
		CHECK_EQ(cuGetErrorString(errors[i], &text), CUDA_SUCCESS);
		CHECK(text != NULL && text[0] != '\0');
	}
	text = "unchanged";
	CHECK_EQ(cuGetErrorName((CUresult)123456, &text),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(text == NULL);
	text = "unchanged";
	CHECK_EQ(cuGetErrorString((CUresult)-9, &text),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(text == NULL);
	CHECK_EQ(cuGetErrorName(CUDA_SUCCESS, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuGetErrorString(CUDA_SUCCESS, NULL), CUDA_ERROR_INVALID_VALUE);
}

static void
check_context_basics(CUdevice dev)
{
	CUcontext first = NULL, second = NULL, current = (CUcontext)&current;
	CUdevice from_ctx = -1;

	CHECK_EQ(cuDevicePrimaryCtxRetain(NULL, dev), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&first, 88),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDevicePrimaryCtxRelease(88), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&first, dev), CUDA_SUCCESS);
	CHECK(first != NULL);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&second, dev), CUDA_SUCCESS);
	CHECK(second == first);
	CHECK_EQ(cuCtxGetCurrent(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == NULL);
	CHECK_EQ(cuCtxGetDevice(&from_ctx), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent((CUcontext)(uintptr_t)1),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == first);
	CHECK_EQ(cuCtxGetDevice(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetDevice(&from_ctx), CUDA_SUCCESS);
	CHECK_EQ(from_ctx, dev);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetDevice(&from_ctx), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(NULL), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == NULL);
	CHECK_EQ(cuCtxSetCurrent(first), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&second, dev), CUDA_SUCCESS);
	CHECK(second == first);
	CHECK_EQ(cuDevicePrimaryCtxRelease(dev), CUDA_SUCCESS);
}

int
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
