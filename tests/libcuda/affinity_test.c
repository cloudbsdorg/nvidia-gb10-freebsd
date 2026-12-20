/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <limits.h>
#include "t.h"

#define BAD_TYPE ((CUexecAffinityType)UINT_MAX)

static void
check_device(CUdevice device)
{
	CUexecAffinityParam affinity = { .type = BAD_TYPE };
	CUcontext context = NULL;
	int supported = -1, count = -1;

	CHECK_EQ(cuDeviceGetExecAffinitySupport(&supported,
	    CU_EXEC_AFFINITY_TYPE_SM_COUNT, device), CUDA_SUCCESS);
	CHECK_EQ(supported, 0);
	CHECK_EQ(cuDeviceGetAttribute(&count,
	    CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, device), CUDA_SUCCESS);
	CHECK(count > 0);
	CHECK_EQ(cuCtxCreate_v3(&context, NULL, 0, CU_CTX_SCHED_AUTO, device),
	    CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetExecAffinity(NULL, CU_EXEC_AFFINITY_TYPE_SM_COUNT),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxGetExecAffinity(&affinity, BAD_TYPE),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(affinity.type, BAD_TYPE);
	CHECK_EQ(cuCtxGetExecAffinity(&affinity, CU_EXEC_AFFINITY_TYPE_SM_COUNT),
	    CUDA_SUCCESS);
	CHECK_EQ(affinity.type, CU_EXEC_AFFINITY_TYPE_SM_COUNT);
	CHECK_EQ(affinity.param.smCount.val, (unsigned int)count);
	CHECK_EQ(cuCtxDestroy(context), CUDA_SUCCESS);
}

static void
check_create_errors(void)
{
	CUcontext context = NULL, current = NULL;
	CUexecAffinityParam param = { .type = BAD_TYPE };

	CHECK_EQ(cuCtxCreate_v3(NULL, NULL, 0, CU_CTX_SCHED_AUTO, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxCreate_v3(&context, NULL, -1, CU_CTX_SCHED_AUTO, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxCreate_v3(&context, NULL, 1, CU_CTX_SCHED_AUTO, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuCtxCreate_v3(&context, &param, 1, CU_CTX_SCHED_AUTO, 0),
	    CUDA_ERROR_INVALID_VALUE);
	param.type = CU_EXEC_AFFINITY_TYPE_SM_COUNT;
	param.param.smCount.val = 1;
	CHECK_EQ(cuCtxCreate_v3(&context, &param, 1, CU_CTX_SCHED_AUTO, -1),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuCtxCreate_v3(&context, &param, 1, CU_CTX_SCHED_AUTO, 0),
	    CUDA_ERROR_UNSUPPORTED_EXEC_AFFINITY);
	CHECK_EQ(cuCtxCreate_v3(&context, NULL, 0, CU_CTX_SCHED_AUTO, -1),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuCtxCreate_v3(&context, NULL, 0, CU_CTX_SCHED_SPIN, 0),
	    CUDA_ERROR_NOT_SUPPORTED);
	CHECK(context == NULL);
	CHECK_EQ(cuCtxGetCurrent(&current), CUDA_SUCCESS);
	CHECK(current == NULL);
}

int
main(void)
{
	CUexecAffinityParam affinity = { .type = BAD_TYPE };
	int supported = -1;

	CHECK_EQ(cuDeviceGetExecAffinitySupport(&supported,
	    CU_EXEC_AFFINITY_TYPE_SM_COUNT, 0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuCtxGetExecAffinity(&affinity, CU_EXEC_AFFINITY_TYPE_SM_COUNT),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuCtxGetExecAffinity(&affinity, CU_EXEC_AFFINITY_TYPE_SM_COUNT),
	    CUDA_ERROR_INVALID_CONTEXT);
	CHECK_EQ(affinity.type, BAD_TYPE);
	CHECK_EQ(cuDeviceGetExecAffinitySupport(NULL,
	    CU_EXEC_AFFINITY_TYPE_SM_COUNT, 0), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetExecAffinitySupport(&supported, BAD_TYPE, 0),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetExecAffinitySupport(&supported,
	    CU_EXEC_AFFINITY_TYPE_SM_COUNT, -1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(supported, -1);
	check_create_errors();
	check_device(0);
	check_device(1);
	return (t_done("execution affinity"));
}
