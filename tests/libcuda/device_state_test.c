/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "t.h"

static void
check_primary(CUdevice dev, int expected)
{
	unsigned int flags = CU_CTX_SCHED_SPIN;
	int active = -1;

	CHECK_EQ(cuDevicePrimaryCtxGetState(dev, &flags, &active), CUDA_SUCCESS);
	CHECK_EQ(active, expected);
	CHECK_EQ(flags, CU_CTX_SCHED_AUTO);
}

int
main(void)
{
	CUuuid first, second, legacy;
	CUcontext primary, other;
	unsigned int flags = CU_CTX_SCHED_SPIN;
	int active = -1;

	CHECK_EQ(cuDeviceGetUuid_v2(&first, 0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuDevicePrimaryCtxGetState(0, &flags, &active),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuCtxGetFlags(&flags), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetUuid_v2(NULL, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetUuid_v2(&first, -1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetUuid_v2(&first, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetUuid_v2(&second, 1), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetUuid(&legacy, 0), CUDA_SUCCESS);
	CHECK_EQ(memcmp(&first, &legacy, sizeof(first)), 0);
	CHECK(memcmp(&first, &second, sizeof(first)) != 0);
	CHECK_EQ(cuDevicePrimaryCtxGetState(-1, &flags, &active),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDevicePrimaryCtxGetState(0, NULL, &active),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDevicePrimaryCtxGetState(0, &flags, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetFlags(NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetFlags(&flags), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(flags, CU_CTX_SCHED_SPIN);
	CHECK_EQ(active, -1);
	check_primary(0, 0);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&primary, 0), CUDA_SUCCESS);
	CHECK_EQ(cuDevicePrimaryCtxRetain(&other, 0), CUDA_SUCCESS);
	check_primary(0, 1);
	check_primary(1, 0);
	CHECK_EQ(cuCtxGetFlags(&flags), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxSetCurrent(primary), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetFlags(&flags), CUDA_SUCCESS);
	CHECK_EQ(flags, CU_CTX_SCHED_AUTO);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	check_primary(0, 1);
	CHECK_EQ(cuDevicePrimaryCtxRelease(0), CUDA_SUCCESS);
	check_primary(0, 0);
	CHECK_EQ(cuCtxGetFlags(&flags), CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(cuCtxCreate(&other, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	check_primary(0, 0);
	flags = CU_CTX_SCHED_YIELD;
	CHECK_EQ(cuCtxGetFlags(&flags), CUDA_SUCCESS);
	CHECK_EQ(flags, CU_CTX_SCHED_AUTO);
	CHECK_EQ(cuCtxDestroy(other), CUDA_SUCCESS);
	return (t_done("Device identity and context state"));
}
