/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * kernel_launch_test.c - the launch with a configuration and its
 * attributes: the contract of the call and every error path of it, on the
 * fake backend.
 *
 * The file is part of the translation unit of kernel_test.c, which includes
 * it after the fixtures it shares with it: it is not a program of its own
 * and it does not compile alone.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <cuda.h>
#include "cuda_internal.h"
#include "t.h"

static CUlaunchConfig
config_make(CUlaunchAttribute *attrs, unsigned count)
{
	CUlaunchConfig config;

	memset(&config, 0, sizeof(config));
	config.gridDimX = 3;
	config.gridDimY = 2;
	config.gridDimZ = 1;
	config.blockDimX = 64;
	config.blockDimY = 1;
	config.blockDimZ = 1;
	config.sharedMemBytes = 256;
	config.attrs = attrs;
	config.numAttrs = count;
	return (config);
}

static CUlaunchAttribute
attribute_make(CUlaunchAttributeID id)
{
	CUlaunchAttribute attribute;

	memset(&attribute, 0, sizeof(attribute));
	attribute.id = id;
	return (attribute);
}

static void
check_launch_ex(void)
{
	CUlaunchAttribute list[4];
	CUlaunchConfig config = config_make(NULL, 0);
	unsigned before = cuda_fake_launch_count();
	CUstream s = NULL;

	cuda_fake_set_executor(executor, NULL);
	CHECK_EQ(cuLaunchKernelEx(NULL, plain, NULL, NULL), CUDA_ERROR_INVALID_VALUE);
	config.numAttrs = 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	config.numAttrs = 0;
	CHECK_EQ(cuda_fake_launch_count(), before);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	CHECK_EQ(seen.grid[0], 3);
	CHECK_EQ(seen.grid[1], 2);
	CHECK_EQ(seen.block[0], 64);
	CHECK_EQ(seen.shared, 256);
	/* The advice that changes nothing is taken, and the launch is made. */
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_IGNORE);
	list[1] = attribute_make(CU_LAUNCH_ATTRIBUTE_PRIORITY);
	list[1].value.priority = -1;
	list[2] = attribute_make(CU_LAUNCH_ATTRIBUTE_CLUSTER_DIMENSION);
	list[2].value.clusterDim.x = 1;
	list[2].value.clusterDim.y = 1;
	list[2].value.clusterDim.z = 1;
	list[3] = attribute_make(CU_LAUNCH_ATTRIBUTE_COOPERATIVE);
	config = config_make(list, 4);
	before = cuda_fake_launch_count();
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_ACCESS_POLICY_WINDOW);
	list[1] = attribute_make(CU_LAUNCH_ATTRIBUTE_SYNCHRONIZATION_POLICY);
	list[2] = attribute_make(CU_LAUNCH_ATTRIBUTE_PROGRAMMATIC_STREAM_SERIALIZATION);
	list[3] = attribute_make(CU_LAUNCH_ATTRIBUTE_MEM_SYNC_DOMAIN);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT);
	list[1] = attribute_make(CU_LAUNCH_ATTRIBUTE_MEM_SYNC_DOMAIN_MAP);
	list[2] = attribute_make(CU_LAUNCH_ATTRIBUTE_CLUSTER_SCHEDULING_POLICY_PREFERENCE);
	list[3] = attribute_make(CU_LAUNCH_ATTRIBUTE_PREFERRED_CLUSTER_DIMENSION);
	list[3].value.clusterDim.x = 1;
	list[3].value.clusterDim.y = 1;
	list[3].value.clusterDim.z = 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	/* What the launch cannot do is refused, by name, and nothing runs. */
	before = cuda_fake_launch_count();
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_COOPERATIVE);
	list[0].value.cooperative = 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "cooperative") != NULL);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_CLUSTER_DIMENSION);
	list[0].value.clusterDim.x = 2;
	list[0].value.clusterDim.y = 1;
	list[0].value.clusterDim.z = 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	list[3].value.clusterDim.z = 2;
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_IGNORE);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_PROGRAMMATIC_EVENT);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(strstr(cudaNativeFailureReason(), "event") != NULL);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_LAUNCH_COMPLETION_EVENT);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	list[0] = attribute_make(CU_LAUNCH_ATTRIBUTE_DEVICE_UPDATABLE_KERNEL_NODE);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_NOT_SUPPORTED);
	list[0] = attribute_make((CUlaunchAttributeID)99);
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuda_fake_launch_count(), before);
	/* The launch itself is the launch of cuLaunchKernel. */
	config = config_make(NULL, 0);
	CHECK_EQ(cuLaunchKernelEx(&config, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	config.hStream = BOGUS_STREAM;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_INVALID_HANDLE);
	config.hStream = NULL;
	config.blockDimX = 0;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	config.blockDimX = 64;
	config.sharedMemBytes = BLOCK_SHARED_OPTIN + 1;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL),
	    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES);
	config.sharedMemBytes = 0;
	CHECK_EQ(cuStreamCreate(&s, 0), CUDA_SUCCESS);
	config.hStream = s;
	CHECK_EQ(cuLaunchKernelEx(&config, plain, NULL, NULL), CUDA_SUCCESS);
	CHECK_EQ(cuStreamDestroy(s), CUDA_SUCCESS);
	cuda_fake_set_executor(NULL, NULL);
}
