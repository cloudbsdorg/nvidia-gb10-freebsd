/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cuda.h>
#include <stdint.h>
#include "t.h"

static void
check_device(CUdevice device)
{
	static const CUgraphMem_attribute attributes[] = {
		CU_GRAPH_MEM_ATTR_USED_MEM_CURRENT,
		CU_GRAPH_MEM_ATTR_USED_MEM_HIGH,
		CU_GRAPH_MEM_ATTR_RESERVED_MEM_CURRENT,
		CU_GRAPH_MEM_ATTR_RESERVED_MEM_HIGH
	};
	cuuint64_t zero = 0, nonzero = 1, bytes;

	for (size_t i = 0; i < sizeof(attributes) / sizeof(attributes[0]); i++) {
		CUgraphMem_attribute attr = attributes[i];
		int peak = attr == CU_GRAPH_MEM_ATTR_USED_MEM_HIGH ||
		    attr == CU_GRAPH_MEM_ATTR_RESERVED_MEM_HIGH;

		bytes = UINT64_MAX;
		CHECK_EQ(cuDeviceGetGraphMemAttribute(device, attr, &bytes), CUDA_SUCCESS);
		CHECK_EQ(bytes, 0);
		CHECK_EQ(cuDeviceSetGraphMemAttribute(device, attr, &zero),
		    peak ? CUDA_SUCCESS : CUDA_ERROR_INVALID_VALUE);
		CHECK_EQ(cuDeviceSetGraphMemAttribute(device, attr, &nonzero),
		    CUDA_ERROR_INVALID_VALUE);
	}
	CHECK_EQ(cuDeviceGraphMemTrim(device), CUDA_SUCCESS);
}

int
main(void)
{
	const CUgraphMem_attribute peak = CU_GRAPH_MEM_ATTR_USED_MEM_HIGH;
	const CUgraphMem_attribute bad = (CUgraphMem_attribute)-1;
	cuuint64_t bytes = UINT64_MAX, zero = 0;
	CUcontext ctx;
	CUdeviceptr d;
	enum { ORDINARY_BYTES = 64 };

	CHECK_EQ(cuDeviceGetGraphMemAttribute(0, peak, &bytes),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuDeviceSetGraphMemAttribute(0, peak, &zero),
	    CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuDeviceGraphMemTrim(0), CUDA_ERROR_NOT_INITIALIZED);
	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetGraphMemAttribute(-1, peak, &bytes),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceSetGraphMemAttribute(-1, peak, &zero),
	    CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGraphMemTrim(-1), CUDA_ERROR_INVALID_DEVICE);
	CHECK_EQ(cuDeviceGetGraphMemAttribute(0, peak, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceSetGraphMemAttribute(0, peak, NULL), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceGetGraphMemAttribute(0, bad, &bytes), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuDeviceSetGraphMemAttribute(0, bad, &zero), CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(bytes, UINT64_MAX);
	check_device(1);
	CHECK_EQ(cuCtxCreate(&ctx, CU_CTX_SCHED_AUTO, 0), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&d, ORDINARY_BYTES), CUDA_SUCCESS);
	check_device(0);
	CHECK_EQ(cuMemFree(d), CUDA_SUCCESS);
	CHECK_EQ(cuCtxDestroy(ctx), CUDA_SUCCESS);
	return (t_done("graph memory accounting"));
}
