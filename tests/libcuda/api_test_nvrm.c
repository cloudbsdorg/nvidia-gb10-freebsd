/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
/* api_test_nvrm.c - the native provider: the devices it reports, and the
 * refusal when the native library it needs is not there.
 */
#include <cuda.h>
#include "t_shared.h"
#include "api_test_internal.h"

int
nvrm_test(void)
{
	int count = -1;
	CUdevice device = -1;
	CUuuid uuid;
	char name[128];
	size_t bytes = 0;
	int value = 0;

	/* The native provider: its devices come from the resource
	 * manager, and every value it reports is one the manager
	 * reported. */
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_SUCCESS);
	CHECK(count > 0);
	CHECK_EQ(cuDeviceGet(&device, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetName(name, sizeof(name), device), CUDA_SUCCESS);
	CHECK(name[0] != '\0');
	CHECK_EQ(cuDeviceGetUuid(&uuid, device), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceTotalMem(&bytes, device), CUDA_SUCCESS);
	CHECK(bytes > 0);
	CHECK_EQ(cuDeviceGetAttribute(&value,
	    CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, device), CUDA_SUCCESS);
	CHECK(value > 0);
	/* An attribute the resource manager does not report: it stays
	 * unavailable, and the library says why. */
	value = -1;
	CHECK_EQ(cuDeviceGetAttribute(&value, CU_DEVICE_ATTRIBUTE_WARP_SIZE,
	    device), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(value == -1);
	CHECK(cudaNativeFailureReason()[0] != '\0');
	return (t_done("api nvrm provider"));
}

/* The native provider without the native library: the library says that
 * the library it needs is not there, and it does not pretend to have a
 * device. */
int
nvrm_absent_test(void)
{
	int count = -1;

	CHECK_EQ(cuInit(0), CUDA_ERROR_NOT_SUPPORTED);
	CHECK(cudaNativeFailureReason()[0] != '\0');
	CHECK_EQ(cuDeviceGetCount(&count), CUDA_ERROR_NOT_SUPPORTED);
	CHECK_EQ(count, -1);
	return (t_done("api nvrm provider without the native library"));
}
