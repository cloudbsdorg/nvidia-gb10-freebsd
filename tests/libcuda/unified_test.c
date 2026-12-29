/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The native provider against libnvrm's unified and discrete fake GPUs.
 */
#include <sys/types.h>
#include <sys/sysctl.h>

#include <unistd.h>

#include <cuda.h>
#include "t.h"

/* Dedicated memory in the discrete fixture, in bytes. */
#define DISCRETE_BYTES (16ULL * 1024 * 1024 * 1024)

int
main(void)
{
	CUcontext context = NULL;
	/* Order of the profiles selected in libcuda_test.sh. */
	enum { SHARED, DISCRETE, NO_LOCAL_MEMORY };
	CUdevice shared = -1, discrete = -1, other = -1;
	static const char expected[] = "NVIDIA Test Unified Adapter";
	char name[sizeof(expected) + 1] = { 0 };
	unsigned pages = 0;
	size_t len = sizeof(pages), capacity = 0, total = 0, available = 0;
	int integrated = 0;

	CHECK_EQ(cuInit(0), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGet(&shared, SHARED), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGet(&discrete, DISCRETE), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceGetAttribute(&integrated,
	    CU_DEVICE_ATTRIBUTE_INTEGRATED, shared), CUDA_SUCCESS);
	CHECK(integrated);
	CHECK_EQ(cuDeviceGetName(name, sizeof(name), shared), CUDA_SUCCESS);
	CHECK_STR(name, expected);
	CHECK_EQ(sysctlbyname("vm.stats.vm.v_page_count", &pages, &len,
	    NULL, 0), 0);
	CHECK_EQ(cuDeviceTotalMem(&capacity, shared), CUDA_SUCCESS);
	CHECK_EQ(capacity, (size_t)pages * getpagesize());
	CHECK_EQ(cuCtxCreate(&context, CU_CTX_SCHED_AUTO, shared), CUDA_SUCCESS);
	CHECK_EQ(cuCtxSetCurrent(context), CUDA_SUCCESS);
	CHECK_EQ(cuMemGetInfo(&available, &total), CUDA_SUCCESS);
	/* The live answer of libnvrm: on the fake backend its own shared pool,
	 * on a real one the memory of the host (nvrm_scripted_test checks it). */
	CHECK(total > 0);
	CHECK(available > 0 && available <= total);
	CHECK_EQ(available % getpagesize(), 0);
	CHECK_EQ(cuCtxDestroy(context), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceTotalMem(&capacity, discrete), CUDA_SUCCESS);
	CHECK_EQ(capacity, DISCRETE_BYTES);
	/* Zero VRAM alone must never expose host memory. */
	CHECK_EQ(cuDeviceGet(&other, NO_LOCAL_MEMORY), CUDA_SUCCESS);
	CHECK_EQ(cuDeviceTotalMem(&capacity, other), CUDA_SUCCESS);
	CHECK_EQ(capacity, 0);
	return (t_done("native unified memory"));
}
