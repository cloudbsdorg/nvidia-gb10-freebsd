/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include "t.h"

int
main(void)
{
	int value = -1;
	const CUdevice_P2PAttribute attrs[] = {
	    CU_DEVICE_P2P_ATTRIBUTE_ACCESS_SUPPORTED,
	    CU_DEVICE_P2P_ATTRIBUTE_NATIVE_ATOMIC_SUPPORTED,
	    CU_DEVICE_P2P_ATTRIBUTE_ONLY_PARTIAL_NATIVE_ATOMIC_SUPPORTED,
	    CU_DEVICE_P2P_ATTRIBUTE_CUDA_ARRAY_ACCESS_SUPPORTED
	};

	CHECK_EQ(cuDeviceCanAccessPeer(&value, 0, 1), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuDeviceGetP2PAttribute(&value, attrs[0], 0, 1),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceCanAccessPeer(NULL, 0, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceCanAccessPeer(&value, -1, 1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceCanAccessPeer(&value, 0, -1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceCanAccessPeer(&value, 0, 0), CUDA_SUCCESS);
	CHECK_EQ(value, 0);
	CHECK_EQ(cuDeviceCanAccessPeer(&value, 1, 0), CUDA_SUCCESS);
	CHECK_EQ(value, 0);
	CHECK_EQ(cuDeviceGetP2PAttribute(NULL, attrs[0], 0, 1), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetP2PAttribute(&value, attrs[0], 0, 0), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetP2PAttribute(&value, attrs[0], -1, 0), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetP2PAttribute(&value, attrs[0], 0, -1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetP2PAttribute(&value, (CUdevice_P2PAttribute)-1, 0, 1),
	    CUDA_ERROR_INVALID_VALUE);
	for (size_t i = 0; i < sizeof(attrs) / sizeof(*attrs); i++) {
		value = -1;
		CHECK_EQ(cuDeviceGetP2PAttribute(&value, attrs[i], 0, 1), CUDA_SUCCESS);
		CHECK_EQ(value, 0);
	}
	CHECK_EQ(cuDeviceGetP2PAttribute(&value,
	    CU_DEVICE_P2P_ATTRIBUTE_PERFORMANCE_RANK, 0, 1), CUDA_SUCCESS);
	CHECK_EQ(value, 0);
	int forward = value;
	CHECK_EQ(cuDeviceGetP2PAttribute(&value,
	    CU_DEVICE_P2P_ATTRIBUTE_PERFORMANCE_RANK, 1, 0), CUDA_SUCCESS);
	CHECK_EQ(value, forward);
	return (t_done("peer capability"));
}
